#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

// The tabs of one mode (0.12.0): Simple, Scientific, Programmer, Date
// calculation and Finance each have a set of their own, like the notepad's
// sheets in Standard mode. A tab is a list of finished calculations, not a
// calculator of its own: the number and the fields belong to the mode, and
// switching tabs changes nothing of them. The converter has a list without
// tabs: its last conversions.
//
// An entry is what a calculation came to: the calculation ("2 + 3", "Loan
// payment: …"), its result and a note (Programmer's number base, the date of
// exchange rates, Finance's further results). A finance entry also keeps
// its inputs, so its year-by-year plan can be written out on request
// ("Include plans") without being stored.
//
// "Copy with results", "Save as …" (Text, Markdown, CSV) and "Save all
// sheets as …" write the entries as the notepad's do (NotepadExport).
class SheetList : public QObject {
    Q_OBJECT
    // "simple", "scientific", "programmer", "date", "finance" or "converter".
    Q_PROPERTY(QString kind READ kind CONSTANT)
    // False for the converter: one list, no tabs.
    Q_PROPERTY(bool tabs READ tabs CONSTANT)
    Q_PROPERTY(QStringList sheets READ sheets NOTIFY sheetsChanged)
    Q_PROPERTY(int currentSheet READ currentSheet NOTIFY sheetsChanged)
    Q_PROPERTY(bool canReopenSheet READ canReopenSheet NOTIFY sheetsChanged)
    // The entries of the tab shown, oldest first: [{expression, result, note}].
    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    // Finance: the exports write each entry's plan under the table.
    Q_PROPERTY(bool withPlans READ withPlans WRITE setWithPlans NOTIFY withPlansChanged)

public:
    static constexpr int MaxSheets = 20;
    static constexpr int MaxTitleLength = 40;
    // Per tab; the oldest entries go first. The converter keeps fewer.
    static constexpr int MaxEntries = 500;
    static constexpr int MaxConversions = 50;

    struct Entry {
        QString expression;
        QString result;
        QString note;
        // Finance only: the calculation (Finance::Calculation) and the
        // fields' texts by key, to work the plan out again; -1 elsewhere.
        int calculation = -1;
        QVariantMap inputs;
        bool operator==(const Entry &other) const {
            return expression == other.expression && result == other.result && note == other.note
                   && calculation == other.calculation && inputs == other.inputs;
        }
    };

    explicit SheetList(const QString &kind, QObject *parent = nullptr);

    QString kind() const { return m_kind; }
    bool tabs() const { return m_kind != QLatin1String("converter"); }
    QStringList sheets() const;
    int currentSheet() const { return m_current; }
    bool canReopenSheet() const { return tabs() && !m_closed.isEmpty() && m_sheets.size() < MaxSheets; }
    QVariantList entries() const;
    bool withPlans() const { return m_withPlans; }
    void setWithPlans(bool on);
    int maxEntries() const { return tabs() ? MaxEntries : MaxConversions; }

    // The tabs, as in the notepad (Notepad::switchSheet and the rest).
    Q_INVOKABLE bool switchSheet(int index);
    // An empty tab at the end, "Sheet N" with the smallest N no tab has,
    // shown at once. Its index, or -1 at MaxSheets (or without tabs).
    Q_INVOKABLE int addSheet();
    // Runs of spaces and line breaks become one space, the ends are trimmed,
    // at most MaxTitleLength characters are kept; an empty title keeps the
    // old one (false).
    Q_INVOKABLE bool renameSheet(int index, const QString &title);
    // The last tab stays. Closing the tab shown shows the next one (the one
    // before, at the end). A tab with entries can be brought back.
    Q_INVOKABLE bool closeSheet(int index);
    // The tab closed last, at its place, shown; the last MaxSheets with
    // entries, for this run only. Its index, or -1.
    Q_INVOKABLE int reopenSheet();
    // No entries; false for no such tab.
    Q_INVOKABLE bool sheetIsEmpty(int index) const;

    // Adds an entry at the end of the tab shown. False (nothing added) when
    // expression or result is empty, or the entry is the same as the last.
    Q_INVOKABLE bool addEntry(const QString &expression, const QString &result, const QString &note = {});
    bool add(const Entry &entry);
    Q_INVOKABLE bool removeEntry(int index);
    Q_INVOKABLE void clearEntries();
    // One entry as a line: "2 + 3 = 5".
    Q_INVOKABLE QString entryText(int index) const;

    // The tab shown with its results: format "text", "markdown" or "csv".
    Q_INVOKABLE QString exportText(const QString &format) const;
    // Writes the tab shown to a local file, the kind by its ending; nothing,
    // or why not.
    Q_INVOKABLE QString saveExport(const QUrl &file) const;
    // Every tab with entries as one Markdown file, "## title" and its table.
    Q_INVOKABLE QString exportAllText() const;
    Q_INVOKABLE QString saveAllExport(const QUrl &file) const;
    Q_INVOKABLE bool fileExists(const QUrl &file) const;

    QJsonObject saveState() const;
    // Read leniently: an entry or tab that is not an object is left out, an
    // empty title gets a free "Sheet N", `current` is kept within the tabs.
    // Nothing (or no tabs) gives one empty "Sheet 1".
    void restoreState(const QJsonObject &state);

    static QString cleanTitle(const QString &title);

signals:
    void sheetsChanged();
    void entriesChanged();
    void withPlansChanged();
    // Anything saveState() writes changed.
    void stateChanged();

private:
    struct Sheet {
        QString title;
        QList<Entry> entries;
    };

    QString freeTitle() const;
    QString render(const QList<Entry> &entries, int format) const;
    QString writeFile(const QUrl &file, const QString &text) const;

    QString m_kind;
    QList<Sheet> m_sheets;
    int m_current = 0;
    QList<QPair<int, Sheet>> m_closed;
    bool m_withPlans = false;
};
