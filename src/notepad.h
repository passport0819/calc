#pragma once

#include <functional>
#include <memory>

#include <QDate>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

#include "aihelper.h"
#include "freetext.h"

// The Standard mode: a notepad of calculations. Every line is calculated on
// its own while it is typed and shows its result beside it; a line
// "Miete = 850" names its result, and lines further down may use the name
// ("Miete × 12"). Lines are read by FreeText (German or English) and
// calculated by Qalc (libqalculate).
//
// A line is one of:
//   empty     nothing typed
//   note      text without a number ("Groceries", "# comment"): no result
//   ok        a result
//   partial   the line stops half-way ("5 +"); the result of the complete
//             part is shown pale
//   question  a word or number means two things; calc asks first
//   error     not understood, or a calculation error; never a number
//   asking    not understood by calc; the AI fallback is being asked
//
// Never a number where calc cannot be sure of it (owner decisions after
// 0.8.0's review): money and a unit next to each other with no operator
// ("45 € Bar", "Monat 50 €", "(20 €) h", a name holding money: "Miete h")
// is an error that says to write × or / (FreeText::Translation::moneyUnit);
// a raised digit behind a gap after another power ("2² ³", "2^3 ²") is not
// understood; a temperature difference in kelvins is not converted onto a
// scale ("30 °C − 20 °C + 5 K in °C", Qalc); a long line whose only digits
// stand inside words ("H2O", "A4") is a note. A word calc reads itself that
// a line above tried as a name ("Stunden = 8") gets a hint instead of a
// number where a later line uses it bare ("Stunden × 20 €"); with a number
// it is the unit as always ("3 Stunden"), see FreeText::Context.
//
// AI fallback (aihelper.h): a line calc does not understand is sent to a
// small model at OpenRouter once it is finished (the cursor has left it),
// with its numbers replaced by placeholders. The model's line is calculated
// like a typed one; the map then has ai: true and aiLine (the line calc
// understood, which aiReplacement() puts in place of the typed one). Readings
// are kept by the masked line in $XDG_STATE_HOME/calc/ai-cache.json (the
// newest 2000), so the same wording is never sent twice; a model's "no
// calculation" is kept for the session only. While the cursor is on such a line it stays
// "not understood" with aiHint: true; nothing goes out while typing.
// Every other AI outcome without a number (asking, no calculation, not
// sent, reading failed, an error, no key) carries a short aiNote, which the
// result column shows beside the line wherever the cursor is.
//
// Answers to questions hold for the line ("this time") or for every line
// ("always"); the latter are kept in calc's settings file
// ($XDG_CONFIG_HOME/calc/settings.json) and shown at the lines they decide,
// where they can be taken back. Saving keeps the keys calc does not know; a
// settings file that cannot be read turns the AI fallback off for the run
// and is moved aside to settings.json.broken before a new one is written.
class CalcEngine;
class QTimer;

class Notepad : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    // One map per line: state, result, number, readAs, message, name,
    // questions [{key, subject, options, labels}], remembered [{key, label,
    // once}] (once: an answer given for this line only).
    Q_PROPERTY(QVariantList lines READ lines NOTIFY linesChanged)
    Q_PROPERTY(int cursorLine READ cursorLine WRITE setCursorLine NOTIFY cursorLineChanged)
    // The map of the line with the cursor.
    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged)
    Q_PROPERTY(bool aiEnabled READ aiEnabled WRITE setAiEnabled NOTIFY aiChanged)
    // False while what was set last could not be written to settings.json.
    Q_PROPERTY(bool settingsSaved READ settingsSaved NOTIFY aiChanged)
    Q_PROPERTY(bool aiHasKey READ aiHasKey NOTIFY aiChanged)
    // False until the key store has answered: nobody knows yet.
    Q_PROPERTY(bool aiKeyKnown READ aiKeyKnown NOTIFY aiChanged)
    Q_PROPERTY(QString aiModel READ aiModel NOTIFY aiChanged)
    // The sheets (G154): their titles in order, and the one shown.
    Q_PROPERTY(QStringList sheets READ sheets NOTIFY sheetsChanged)
    Q_PROPERTY(int currentSheet READ currentSheet NOTIFY sheetsChanged)
    // 0.10.3: a closed sheet waits and there is room for it (reopenSheet).
    Q_PROPERTY(bool canReopenSheet READ canReopenSheet NOTIFY sheetsChanged)

public:
    // An empty settingsPath means $XDG_CONFIG_HOME/calc/settings.json.
    explicit Notepad(const QString &settingsPath = {}, QObject *parent = nullptr);
    ~Notepad() override;

    // How long after the last change a line that ran out of its time is
    // calculated once more; for the tests (-1: RetryDelayMs).
    static constexpr int RetryDelayMs = 2000;
    static void setRetryDelay(int ms);
    // Such a line waits to be calculated again.
    bool retryPending() const;

    QString text() const { return m_text; }
    void setText(const QString &text);
    QVariantList lines() const { return m_lines; }
    int cursorLine() const { return m_cursorLine; }
    void setCursorLine(int line);
    // A change typed in the editor: the new text and where the cursor now
    // is, so the line with the cursor is known while the lines are
    // calculated (setText and then setCursorLine would calculate with the
    // old cursor line and could ask the AI about the line being typed).
    Q_INVOKABLE void edit(const QString &text, int cursorPosition);
    QVariantMap current() const;

    // The line a text position is in, and where a line starts.
    Q_INVOKABLE int lineAt(int position) const;
    Q_INVOKABLE int lineStart(int line) const;
    // The lines first .. first + count - 1 (fewer at the end): the page
    // shows results only for the lines in view, and a long sheet is not
    // handed over whole for each of them (review F-009 of 03.12.2026).
    Q_INVOKABLE QVariantList linesFrom(int first, int count) const;
    // The most lines one linesFrom call handed over since the last reset
    // (for the tests: the page never asks for the whole sheet at once).
    int linesFromMost(bool reset = false) const;
    // The reference slot in calc that the value of a line is stored in, -1
    // for a line that keeps none; no other line of any notepad has it while
    // this one does (review F-008 of 03.12.2026).
    int referenceSlot(int line) const;
    // How many lines were calculated (not taken over) since the last reset;
    // for the tests: a line that only moved is not calculated again.
    int linesCalculated(bool reset = false);

    // What a calculator key does to the text: one replacement
    // {start, end, text, cursor}, or an empty map when the key does nothing.
    // Keys: digits, ".", "+", "-", "*", "/", "%", "back", "CE" (clear the
    // line), "C" (clear everything), "=" (new line), "negate", "inverse",
    // "square", "sqrt".
    Q_INVOKABLE QVariantMap applyKey(const QString &command, int cursor, int selectionStart = -1,
                                     int selectionEnd = -1) const;

    // The other ways the result of a line can be shown, for the menu on a
    // right-click on it: [{label, result, start, end, text, cursor}], each
    // the replacement that writes the conversion into the line ("5 km"
    // becomes "5 km in mi") and the result the line then has. Only what
    // calc calculates, and only what differs from the result now; nothing
    // for a line without a finished result or one the AI read. At most 12.
    Q_INVOKABLE QVariantList showAs(int line) const;
    // Called with the entry of showAs() the menu writes into the line:
    // the "this time" answers of the line go with its new text, so calc
    // does not ask again. Returns the entry, or nothing when it no longer
    // fits the line.
    Q_INVOKABLE QVariantMap useShowAs(int line, const QVariantMap &entry);

    // Writes `text` over [start, end) of the editor's document (a
    // QQuickTextDocument) as one undo step of its own: a removal and an
    // insertion go back together, and the step is not joined to the typing
    // right before it, as a plain insertion behind typed text would be.
    // Undoing it puts the cursor back to `cursorBefore`.
    Q_INVOKABLE void writeAsOneStep(QObject *document, int start, int end, const QString &text,
                                    int cursorBefore) const;

    // Answers a question of a line, for this line or always.
    Q_INVOKABLE void answer(int line, const QString &key, const QString &option, bool always);
    // Takes back an "always" answer; the question comes back.
    Q_INVOKABLE void forget(const QString &key);
    // 0.11.4: takes back a "this time" answer of a line; that line asks
    // again (or goes by the "always" answer, where there is one).
    Q_INVOKABLE void unanswer(int line, const QString &key);
    Q_INVOKABLE QStringList rememberedKeys() const { return m_always.keys(); }

    // Exchange rates changed: every line is calculated again.
    void ratesChanged() { recalculate(0); }

    // The plain number of a line's result, for the memory; empty when the
    // line has no unitless result.
    Q_INVOKABLE QString numberOf(int line) const;

    // The memory keys in the Standard mode work with the calculator's
    // memory list: MS, M+ and M- take the result of the line with the
    // cursor (only a number without unit), MR puts a memory item at the
    // cursor, MC clears. index -1 means the newest item / the whole memory.
    // Returns false when the key does nothing.
    void setCalculator(CalcEngine *calc) { m_calc = calc; }
    Q_INVOKABLE bool memoryKey(const QString &command, int index = -1);
    // Puts the result of a history entry at the cursor.
    Q_INVOKABLE bool insertHistory(int index);

    // The notepad with its results for other programs (NotepadExport):
    // format is "text", "markdown" or "csv". Only finished results are in it.
    Q_INVOKABLE QString exportText(const QString &format) const;
    // Writes that to a local file, in the format its name asks for (".md",
    // ".csv", otherwise text), as UTF-8 and whole or not at all. Returns
    // nothing, or why it could not be saved.
    Q_INVOKABLE QString saveExport(const QUrl &file) const;
    // Whether a local file is there already (for asking before saving
    // over one under a name the file dialog did not see).
    Q_INVOKABLE bool fileExists(const QUrl &file) const;

    // The suggestions for the word that ends at position (the list under
    // the cursor while typing): {start, prefix, items: [{text, kind}]},
    // kind "name", "unit", "function", "word" or "form" (a way to show the
    // result, behind a conversion word); an empty map for none.
    // At least two letters, the cursor at the end of the word, not in a
    // name, label or comment; a line that is a note gets none (see
    // docs/SPEC.md, "Suggestions while typing"). Taking one replaces
    // [start, position) by its text. Reads only the text: no calculation.
    Q_INVOKABLE QVariantMap completions(int position) const;
    // The words completions() offers besides the names, [{text, kind}], in
    // their order (for the test that calc reads every one of them).
    static QVariantList completionWords();

    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);
    QString settingsPath() const { return m_settingsPath; }
    bool settingsSaved() const { return m_settingsSaved; }
    // How long a save waits for the settings file while another window
    // saves (milliseconds); tests set it to 0.
    static int settingsLockWait() { return s_settingsLockWait; }
    static void setSettingsLockWait(int milliseconds) { s_settingsLockWait = milliseconds; }

    // The AI fallback; without a client (tests, calc --ai-bench) there is none.
    void setAi(AiClient *client);
    bool aiEnabled() const { return m_aiEnabled; }
    void setAiEnabled(bool enabled);
    // False in a further window (calc --new-window, F-020): its AI answers
    // stay in memory and the cache file is never written.
    void setAiCacheKept(bool kept) { m_aiCacheKept = kept; }
    // The switch as the settings file says now (another window may have
    // changed it); before anything goes out and when the AI settings open.
    Q_INVOKABLE void syncAiSwitch();
    // Whether there is a key, as the key store last said; asks it when it
    // was not asked yet.
    bool aiHasKey();
    bool aiKeyKnown() const { return m_aiKeyChecked; }
    // Asks the key store again: another window may have saved or removed the
    // key. When the AI settings open, and by itself before a line goes out.
    Q_INVOKABLE void lookUpAiKey();
    QString aiModel() const { return m_aiModel; }
    // Stores the OpenRouter key in the keyring; an empty key is refused.
    Q_INVOKABLE bool setAiKey(const QString &key);
    // Removes the key from the keyring.
    Q_INVOKABLE bool removeAiKey();
    // The replacement {start, end, text, cursor} that puts the line the AI
    // found in place of what was typed; empty when the line has none. The
    // line's "this time" answers go over to the replaced line.
    Q_INVOKABLE QVariantMap aiReplacement(int line);
    // Sends a line's sentence to the AI once more: only for a line that
    // shows what became of an earlier question (aiAgain in its map: the
    // answer was rejected, no calculation, the request failed, and there is
    // an OpenRouter key), also with the cursor in it. One request; false
    // when nothing was asked, and then nothing changed. The
    // earlier outcome stays remembered until the new answer is there.
    Q_INVOKABLE bool askAgain(int line);
    // Where the key comes from and goes to: the keyring in the app
    // (AiKey), nothing unless set, so tests never touch the real keyring.
    // MayBlock: load may take its time (a locked keyring waits for the
    // user), so it is called in another thread, and what needs the key
    // waits, never the window.
    enum class KeyStore { AnswersAtOnce, MayBlock };
    void setKeyStore(std::function<QString()> load, std::function<bool(const QString &)> store,
                     KeyStore kind = KeyStore::AnswersAtOnce);
    QString aiCachePath() const { return m_aiCachePath; }
    // The line calc calculates for a model's answer (with placeholders) to
    // the masked line, or empty, with *why set, when the answer fails a
    // check: its numbers (Ai::unmask), its names (Ai::namesKept: sent are
    // the names sent with the line, known all names of the notepad), a
    // typed minus (Ai::signsKept), or calc's own label, name or comment in
    // it. The notepad and calc --ai-bench judge with it alike, so a
    // measurement says what the notepad would show.
    static QString aiAnswerLine(const QString &expression, const Ai::Masked &masked, const QStringList &sent,
                                const QStringList &known, QString *why = nullptr);

    // Sheets (G154): several notepads in one, shown one at a time. Each has
    // its own text, names, "this time" answers and cursor; the "always"
    // answers, the AI cache and the settings are the same for all. Only the
    // sheet shown is calculated: text(), lines() and the rest are its own.
    // Switching finishes no line, so nothing goes to the AI or into the
    // history; a line being typed is still being typed when its sheet comes
    // back. cursorPosition is where the cursor stands in the sheet that is
    // left, -1 for where the last change left it.
    static constexpr int MaxSheets = 20;
    static constexpr int MaxTitleLength = 40;
    QStringList sheets() const;
    bool canReopenSheet() const { return !m_closedSheets.isEmpty() && m_sheets.size() < MaxSheets; }
    int currentSheet() const { return m_currentSheet; }
    // False for the sheet shown or one that is not there.
    Q_INVOKABLE bool switchSheet(int index, int cursorPosition = -1);
    // Adds an empty sheet at the end, "Sheet N" with the smallest N no sheet
    // has, and shows it. Its index, or -1 when there are MaxSheets already.
    Q_INVOKABLE int addSheet(int cursorPosition = -1);
    // Line breaks and runs of spaces become one space, the ends are trimmed,
    // and at most MaxTitleLength characters are kept; an empty title keeps
    // the old one (false).
    Q_INVOKABLE bool renameSheet(int index, const QString &title);
    // The last sheet stays. Closing the sheet shown shows the next one (the
    // one before, at the end). cursorPosition: where the cursor stands in
    // the sheet shown, kept with it for reopenSheet (as in switchSheet).
    Q_INVOKABLE bool closeSheet(int index, int cursorPosition = -1);
    // 0.10.2: brings back the sheet closed last (Ctrl+Shift+T) at the place
    // it had, with its title, text and answers, and shows it. Only sheets
    // with text are kept, the last MaxSheets, for this run only. Its index,
    // or -1 when none is waiting or MaxSheets are open.
    Q_INVOKABLE int reopenSheet(int cursorPosition = -1);
    // 0.10.2: every sheet with text as one Markdown file, "## title" and the
    // table "Save as …" writes for it, in the order of the tabs. The sheets
    // not shown are calculated for it without the AI (nothing leaves the
    // computer for an export); the sheet shown is as it is. Nothing is
    // switched and nothing of the notepad shown changes.
    Q_INVOKABLE QString exportAllText() const;
    // Writes that to a local file, whole or not at all; nothing, or why not.
    Q_INVOKABLE QString saveAllExport(const QUrl &file) const;
    // Nothing but spaces and empty lines in it; false for no such sheet.
    Q_INVOKABLE bool sheetIsEmpty(int index) const;

    // 0.13.0 (E15): opens a local text or Markdown file (NotepadImport) as
    // a new sheet after the others, titled by the file's name without its
    // ending, and shows it with the cursor at its end. A file calc wrote
    // with "Save as …" or "Save all sheets as …" comes back as the lines
    // that were typed, without the results. Nothing is opened for a file
    // over 1 MiB, one that is not UTF-8 text or cannot be read, or when
    // MaxSheets are open. Returns nothing, or why it was not opened.
    // The lines of the file are never sent to the AI by themselves: a line
    // whose text is still as it came from the file is not asked about;
    // once it is changed it is a typed line like any other. This holds
    // for the sheet as long as it is kept, also after a restart.
    Q_INVOKABLE QString openFile(const QUrl &file, int cursorPosition = -1);

    // 0.13.0 (E14): the formula templates (NotepadTemplates), in their
    // order: [{title, keywords, text}].
    Q_INVOKABLE QVariantList templates() const;
    // Where template `index` goes for a cursor at `position`: the
    // replacement {start, end, text, cursor} that puts its lines in a
    // block of their own (in place of an empty line, with an empty line to
    // text above and below; else after the block with the cursor, after an
    // empty line), the cursor at their end; an empty map for no such
    // template.
    Q_INVOKABLE QVariantMap templateInsertion(int index, int position) const;

signals:
    void textChanged();
    void linesChanged();
    void cursorLineChanged();
    void currentChanged();
    // The text or a "this time" answer changed: the session saves.
    void stateChanged();
    // Text for the cursor position, from the memory or the history.
    void insertRequested(const QString &text);
    void aiChanged();
    // A sheet was added, renamed, closed, or another one is shown.
    void sheetsChanged();
    // Another sheet is shown (also after restoreState): the editor takes
    // text() as it is, without it counting as typing, and puts its cursor
    // at cursorPosition.
    void sheetSwitched(int cursorPosition);

private:
    struct Env {
        QString name;
        int slot; // the reference slot its value is in
        bool valid;
        // A line that is exactly a percentage ("Rabatt = 15 %"): the
        // percentage as calc types it ("15"), else empty. A use of the name
        // reads as if it had been typed there, so "Preis - Rabatt" takes
        // 15 % off.
        QString percent;
        bool money; // its line is an amount of money ("Miete = 850 €")
        bool dollars; // its result has US dollars in it ("Preis = 5 $", "Lohn = 20 $/h")
        // What "read as" shows for it instead of the name: the result of a
        // line above that a line uses without a name (see Names::block).
        QString shown = {};
        // A line whose result is a date ("deadline = today + 6 weeks"):
        // that date. Its reference holds no value; a line using the name
        // calculates with the date (NotepadDates).
        QDate date = {};
    };
    // A name's entry from the map of its line and the slot of its value.
    static Env envOf(const QVariantMap &map, int slot);
    // The names of the lines above one line, for looking up the words of
    // that line: built once per recalculation and grown line by line, so a
    // line costs one pass over its words, however many names there are.
    struct Names {
        QList<Env> env;                    // in the order of the lines
        QHash<QString, int> latest;        // lower-case name -> its last definition in env
        int maxWords = 0;                  // the most words a name has
        QSet<QString> refused;             // lower case: calc's own words tried as a name
        void add(const Env &e);
        void addRefused(const QString &name); // refusedName of a line above, or empty
        // The lines with a result since the last empty line, each stored in
        // its slot: what "+ 20 %", "prev", "Summe" and "Mittel" use.
        struct Above {
            Env env;
            bool aggregate; // a "Summe" or "Mittel" line, left out of the next one
        };
        QList<Above> block;
        // Set by withAbove() for one line (aboveFor, its calculated part):
        // what is calculated instead of the typed text ("" = the typed
        // text), the length of the reference put in front of "+ 20 %", and
        // the message when there is no line above to use.
        QString aboveFor;
        QString aboveText;
        int abovePrefix = 0;
        // The conversion behind "Summe" or "Mittel" as typed (" in h"),
        // at the end of aboveText too.
        QString aboveRest;
        QString aboveMissing;
    };
    // The names for a line that uses the lines above it; none when it
    // does not (then the line is calculated with names itself).
    static std::optional<Names> withAbove(const QString &expr, const Names &names);
    // A line's names replaced by the references calc calculates with.
    struct Resolved {
        QString text;                          // the expression with the references
        QHash<QString, QString> placeholders;  // reference -> name as defined
        QString unusable;                      // a name used that has no result
        // A name that calc could read as its own words, right after an
        // amount ("1000 € pro Kopf" with the name "pro Kopf").
        QString afterAmount;
        FreeText::Context context;             // the money among the references
        QList<int> used;                       // the reference slots used
        QList<int> names;                      // each name used, as its index in Names::env (percentages too)
        QHash<QString, QDate> dates;           // reference -> the date its line came to
        // Where the names stood: in the typed expression and in text.
        struct Span {
            int typedStart;
            int typedEnd;
            int start;
            int end;
        };
        QList<Span> spans;                     // left to right
        // The place in the typed expression of a place in text; -1 inside
        // what took the place of a name.
        int typedAt(int at) const;
    };
    Resolved resolve(const QString &expr, const Names &names) const;
    // What a line's result is calculated from, as one text: the line, the
    // references it uses with the versions of their values, its answers,
    // the AI switch, the rates and the day. Two lines with the same key
    // have the same result (except where the AI took part, which
    // recalculate() never takes over), wherever they stand.
    // stored: the line keeps its result in a slot for a line below that
    // uses it without a name ("+ 20 %", "Summe").
    QString reuseKey(const QString &line, const Names &names, bool stored) const;
    // viaAi: the AI fallback took part, so the result may change without
    // anything in the key changing.
    QVariantMap evaluateLine(int index, const QString &line, const Names &names, bool *viaAi = nullptr);
    // choicesLine: whose "this time" answers apply (the typed line when an
    // AI reading of it is calculated); line itself when empty.
    QVariantMap evaluatePlain(int index, const QString &line, const Names &names,
                              const QString &choicesLine = QString()) const;
    // The names and the block of lines above one line, as recalculate()
    // has them when it comes to that line.
    Names namesAbove(int line) const;
    bool aiJobStillWanted(const QString &key) const;
    bool storeAiKey(const QString &key);
    void aiAnswered(const QString &masked, const AiClient::Answer &answer);
    void aiDropped();
    // keyFresh: the key store has just answered; it is asked first otherwise.
    void aiSendNext(bool keyFresh = false);
    // Takes over what the key store said; true when anything is different.
    bool takeAiKey(const QString &key);
    void aiKeyFound(quint64 lookup, const QString &key);
    // There is no key: nothing waits any longer, and the lines say so.
    void aiGoesWithout();
    void dropAskAgain();
    void loadAiCache();
    void saveAiCache();
    void recalculate(int from);
    // Lines that ran out of their time (map "outOfTime"), each tried once
    // more by its key (see recalculate).
    bool retryWanted(int line) const;
    void retryOutOfTime();
    QTimer *m_retry = nullptr;
    QSet<QString> m_retried;
    // The history: a line that was typed in goes there once it is left
    // with a result. lineLeft() is called after the lines are calculated
    // again; index is where the left line was.
    void lineLeft(int index);
    void lineFinished(int at, const QString &text);
    void historyFromAi();
    QMap<QString, QString> choicesFor(const QString &line) const;
    void loadSettings();
    QJsonObject readSettings(bool *ok) const;
    bool moveSettingsAside();
    // Reads the file again, changes only what change() changes, and takes
    // over what the other window saved (F-019): one window never writes the
    // old state of another setting back.
    bool saveSettings(const std::function<void(QJsonObject &root)> &change);
    bool writeSettings(const std::function<void(QJsonObject &root)> &change);
    // Takes over the switch and the "always" answers another window saved.
    void takeOverSettings(const QJsonObject &root);
    void applyAiEnabled(bool enabled);
    bool switchFromFile(bool enabled) const;

    CalcEngine *m_calc = nullptr;
    QString m_text;
    QStringList m_lineTexts;
    QVariantList m_lines;
    // Beside each line of m_lines: the key it was calculated under (see
    // reuseKey) and, for a line with a name or one a line below uses, the
    // reference slot its value is in and the version of that value. A
    // recalculation takes over the result of a line whose key is unchanged,
    // with its slot, instead of calculating it again: also when lines were
    // put in or taken out above it, or its sheet was not shown meanwhile.
    struct Calculated {
        QString key;
        quint64 version = 0;
        int slot = -1;
        bool stored = false; // a line below may use it without a name
        // From the map of the line, for the names of the lines below.
        bool usable = false;
        bool aggregate = false;
        QString refused; // refusedName
        QString shown;   // result
        Env env{};       // only with a slot
    };
    QList<Calculated> m_calculated;
    int m_linesCalculated = 0;
    // Gives the slots of these lines back.
    void releaseSlots(QList<Calculated> &lines);
    // What a line below may use of line i: its name, and in its block.
    void addLineTo(Names &names, int i, bool keeps) const;
    // Which lines a line below uses without a name (they keep their
    // result): every line of a block above a "+ 20 %", "prev" or "Summe".
    QList<bool> linesUsedBelow() const;
    // The day the lines were calculated on: after midnight "today" moved,
    // so every line is calculated again (review F-010).
    QDate m_calculatedDay;
    // Reference slot -> version of the value in it, counted up every time
    // a line stores or empties it; a line that uses the slot is
    // calculated again when the version changed.
    QHash<int, quint64> m_slotVersions;
    quint64 m_nextVersion = 0;
    int m_cursorLine = 0;
    // Where each line starts, counted once after a change of m_lineTexts
    // (review F-009 of 03.12.2026: the page asks it for every line).
    mutable QList<int> m_lineStarts;
    mutable bool m_lineStartsStale = true;
    mutable int m_linesFromMost = 0;
    QString m_settingsPath;
    bool m_settingsSaved = true;
    static inline int s_settingsLockWait = 2000;
    QMap<QString, QString> m_always;
    // A notepad of its own for exportAllText, made at its first use.
    mutable std::unique_ptr<Notepad> m_exporter;
    // "this time" answers, by the text of the line they were given for.
    QHash<QString, QMap<QString, QString>> m_lineChoices;
    void giveAnswers(const QString &from, const QString &to);
    // The first line that got an answer that way and is not calculated with
    // it yet; past the end for none.
    int m_answeredFrom = std::numeric_limits<int>::max();
    // The line with the cursor was typed in since the cursor came to it;
    // m_editedText is its text after the last change.
    bool m_edited = false;
    QString m_editedText;
    // Lines left while the AI was still being asked: into the history once
    // the answer gives them a result.
    QStringList m_historyWaiting;

    struct AiCached {
        bool understood = false;
        QString expression; // with placeholders
        quint64 order = 0;  // when it was answered; a full cache keeps the newest
    };
    struct AiJob {
        QString key;
        QString masked;
        QStringList names;
    };
    AiClient *m_ai = nullptr;
    bool m_aiEnabled = true;
    bool m_aiCacheKept = true;
    bool m_aiSwitchUnsaved = false; // this window's switch is not in the file yet
    QString m_aiModel;
    bool m_aiKeyChecked = false;          // the key store has answered
    bool m_aiHasKey = false;              // what it said last
    quint64 m_aiKeyLookup = 0;            // the lookup under way in another thread, 0 for none
    quint64 m_aiKeyLookups = 0;           // counts them; the answer to an older one is dropped
    bool m_aiKeyFresh = false;            // it has just said that there is none
    // Masked lines that went without a key, so that not every recalculation
    // looks for one again; a line is looked up again once it is typed in.
    QSet<QString> m_aiNoKey;
    // Where a lookup's thread finds this notepad, as long as it is there.
    struct KeyReceiver {
        QMutex mutex;
        Notepad *pad = nullptr;
    };
    std::shared_ptr<KeyReceiver> m_keyReceiver;
    KeyStore m_keyStoreKind = KeyStore::AnswersAtOnce;
    QString m_aiCachePath;
    QHash<QString, AiCached> m_aiCache;   // masked line (+ names) -> answer
    quint64 m_aiCacheOrder = 0;           // the order of the newest answer
    QHash<QString, QString> m_aiFailed;   // masked line -> why, this session only
    QList<AiJob> m_aiQueue;
    QString m_aiAsking;                   // key of the request under way
    QString m_aiAgain;                    // key a click asked again, until it is answered
    std::function<QString()> m_keyLoad;
    std::function<bool(const QString &)> m_keyStore;

    // The sheets. The one shown lives in m_text, m_lineTexts, m_lineChoices,
    // m_cursorPosition and m_edited; its entry here is written back when
    // another one is shown.
    struct Sheet {
        QString title;
        QString text;
        QHash<QString, QMap<QString, QString>> choices;
        int cursor = 0;
        // The line with the cursor was being typed (for this run only).
        bool edited = false;
        QString editedText;
        // The lines as they came from an opened file (openFile): never
        // sent to the AI while their text is unchanged.
        QSet<QString> fromFile;
        // Its lines as they were calculated when another sheet was shown
        // (for this run only), so coming back to it calculates nothing
        // that did not change; empty for the sheet shown.
        QVariantList lines;
        QList<Calculated> calculated;
        Sheet withoutResults() const {
            Sheet s = *this;
            s.lines.clear();
            s.calculated.clear();
            return s;
        }
    };
    QSet<QString> m_fromFile; // of the sheet shown
    // The lines of an opened file's text: calc's own export without the
    // results it wrote (NotepadImport), any other text as it is.
    QStringList importedLines(const QString &text) const;
    QList<Sheet> m_sheets;
    int m_currentSheet = 0;
    // Closed sheets with text, the last closed at the end, with the index
    // each had (reopenSheet).
    QList<QPair<int, Sheet>> m_closedSheets;
    // Where the cursor was after the last change, for the sheet's cursor.
    int m_cursorPosition = 0;
    // Counted up whenever another sheet is shown: a line left before that
    // is decided with what it was when it was left (lineLeft).
    quint64 m_sheetSwitches = 0;
    QString freeSheetTitle() const;
    static QString cleanTitle(const QString &title);
    void storeSheet(int cursorPosition);
    void showSheet(int index);
    static QJsonObject choicesToJson(const QHash<QString, QMap<QString, QString>> &choices, const QStringList &lines);
    static QHash<QString, QMap<QString, QString>> choicesFromJson(const QJsonObject &choices);
};
