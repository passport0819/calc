#include "sheetlist.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QSaveFile>

#include "finance.h"
#include "notepadexport.h"

namespace {

using NotepadExport::Format;

// The column titles of every list (the notepad's say "Line").
const QStringList Titles {QStringLiteral("Calculation"), QStringLiteral("Result"), QStringLiteral("Note")};

// The expression line of the keypads ends in "=", which the list writes itself.
QString withoutEquals(const QString &expression) {
    QString text = expression.trimmed();
    if (text.endsWith(QLatin1Char('=')))
        text.chop(1);
    return text.trimmed();
}

QJsonObject entryToJson(const SheetList::Entry &entry) {
    QJsonObject o {{QStringLiteral("expression"), entry.expression}, {QStringLiteral("result"), entry.result}};
    if (!entry.note.isEmpty())
        o.insert(QStringLiteral("note"), entry.note);
    if (entry.calculation >= 0) {
        o.insert(QStringLiteral("calculation"), entry.calculation);
        o.insert(QStringLiteral("inputs"), QJsonObject::fromVariantMap(entry.inputs));
    }
    return o;
}

// The plan of a finance entry, worked out again from its inputs: the
// header and one list of texts a year, or nothing.
QList<QStringList> planOf(const SheetList::Entry &entry) {
    if (entry.calculation < 0)
        return {};
    const Finance::Outcome outcome = Finance::evaluate(entry.calculation, entry.inputs);
    if (!outcome.ok || outcome.plan.isEmpty())
        return {};
    QList<QStringList> rows {outcome.planHeader};
    rows += outcome.plan;
    return rows;
}

// A plan as aligned columns, every line indented by four spaces.
QString planAsText(const QList<QStringList> &plan) {
    QList<int> widths;
    for (const QStringList &row : plan)
        for (int c = 0; c < row.size(); ++c) {
            if (widths.size() <= c)
                widths << 0;
            widths[c] = qMax(widths.at(c), int(row.at(c).size()));
        }
    QString out;
    for (const QStringList &row : plan) {
        QString line = QStringLiteral("    ");
        for (int c = 0; c < row.size(); ++c) {
            // The first column (the year) to the left, the numbers to the right.
            line += c == 0 ? row.at(c).leftJustified(widths.at(c)) : row.at(c).rightJustified(widths.at(c));
            if (c + 1 < row.size())
                line += QStringLiteral("  ");
        }
        while (line.endsWith(QLatin1Char(' ')))
            line.chop(1);
        out += line + QLatin1Char('\n');
    }
    return out;
}

QString planAsMarkdown(const QList<QStringList> &plan) {
    QString out;
    for (int r = 0; r < plan.size(); ++r) {
        QStringList cells;
        for (const QString &cell : plan.at(r))
            cells << NotepadExport::markdownText(cell);
        out += QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |\n");
        if (r == 0) {
            QStringList rule {QStringLiteral("---")};
            for (int c = 1; c < plan.at(0).size(); ++c)
                rule << QStringLiteral("---:");
            out += QStringLiteral("| ") + rule.join(QStringLiteral(" | ")) + QStringLiteral(" |\n");
        }
    }
    return out;
}

QString planAsCsv(const QList<QStringList> &plan) {
    QString out;
    for (const QStringList &row : plan) {
        QStringList cells;
        for (const QString &cell : row)
            cells << NotepadExport::csvField(cell);
        out += cells.join(QLatin1Char(',')) + QStringLiteral("\r\n");
    }
    return out;
}

} // namespace

SheetList::SheetList(const QString &kind, QObject *parent) : QObject(parent), m_kind(kind) {
    m_sheets.append({QStringLiteral("Sheet 1"), {}});
}

QStringList SheetList::sheets() const {
    QStringList titles;
    for (const Sheet &sheet : m_sheets)
        titles << sheet.title;
    return titles;
}

QVariantList SheetList::entries() const {
    QVariantList list;
    for (const Entry &entry : m_sheets.at(m_current).entries)
        list.append(QVariantMap {{QStringLiteral("expression"), entry.expression},
                                 {QStringLiteral("result"), entry.result},
                                 {QStringLiteral("note"), entry.note}});
    return list;
}

void SheetList::setWithPlans(bool on) {
    if (on == m_withPlans)
        return;
    m_withPlans = on;
    emit withPlansChanged();
    emit stateChanged();
}

QString SheetList::freeTitle() const {
    const QStringList titles = sheets();
    for (int n = 1;; ++n) {
        const QString title = QStringLiteral("Sheet %1").arg(n);
        if (!titles.contains(title))
            return title;
    }
}

QString SheetList::cleanTitle(const QString &title) {
    QString clean = title.simplified();
    clean.truncate(MaxTitleLength);
    // Never half of a character outside the BMP: the field a title is typed
    // into cuts one in two at its 40th place as well.
    if (!clean.isEmpty() && clean.back().isHighSurrogate())
        clean.chop(1);
    return clean.trimmed();
}

bool SheetList::switchSheet(int index) {
    if (!tabs() || index < 0 || index >= m_sheets.size() || index == m_current)
        return false;
    m_current = index;
    emit sheetsChanged();
    emit entriesChanged();
    emit stateChanged();
    return true;
}

int SheetList::addSheet() {
    if (!tabs() || m_sheets.size() >= MaxSheets)
        return -1;
    m_sheets.append({freeTitle(), {}});
    m_current = int(m_sheets.size()) - 1;
    emit sheetsChanged();
    emit entriesChanged();
    emit stateChanged();
    return m_current;
}

bool SheetList::renameSheet(int index, const QString &title) {
    const QString clean = cleanTitle(title);
    if (!tabs() || index < 0 || index >= m_sheets.size() || clean.isEmpty())
        return false;
    if (clean != m_sheets.at(index).title) {
        m_sheets[index].title = clean;
        emit sheetsChanged();
        emit stateChanged();
    }
    return true;
}

bool SheetList::closeSheet(int index) {
    if (!tabs() || index < 0 || index >= m_sheets.size() || m_sheets.size() <= 1)
        return false;
    if (!m_sheets.at(index).entries.isEmpty()) {
        m_closed.append({index, m_sheets.at(index)});
        while (m_closed.size() > MaxSheets)
            m_closed.removeFirst();
    }
    m_sheets.removeAt(index);
    const bool shown = index == m_current;
    if (shown)
        m_current = qMin(index, int(m_sheets.size()) - 1);
    else if (index < m_current)
        --m_current;
    emit sheetsChanged();
    if (shown)
        emit entriesChanged();
    emit stateChanged();
    return true;
}

int SheetList::reopenSheet() {
    if (!canReopenSheet())
        return -1;
    const QPair<int, Sheet> closed = m_closed.takeLast();
    const int at = qBound(0, closed.first, int(m_sheets.size()));
    m_sheets.insert(at, closed.second);
    m_current = at;
    emit sheetsChanged();
    emit entriesChanged();
    emit stateChanged();
    return at;
}

bool SheetList::sheetIsEmpty(int index) const {
    if (index < 0 || index >= m_sheets.size())
        return false;
    return m_sheets.at(index).entries.isEmpty();
}

bool SheetList::addEntry(const QString &expression, const QString &result, const QString &note) {
    Entry entry;
    entry.expression = expression;
    entry.result = result;
    entry.note = note;
    return add(entry);
}

bool SheetList::add(const Entry &given) {
    Entry entry = given;
    entry.expression = withoutEquals(entry.expression);
    entry.result = entry.result.trimmed();
    entry.note = entry.note.trimmed();
    if (entry.expression.isEmpty() || entry.result.isEmpty())
        return false;
    QList<Entry> &list = m_sheets[m_current].entries;
    if (!list.isEmpty() && list.constLast() == entry)
        return false;
    list.append(entry);
    while (list.size() > maxEntries())
        list.removeFirst();
    emit entriesChanged();
    emit stateChanged();
    return true;
}

bool SheetList::removeEntry(int index) {
    QList<Entry> &list = m_sheets[m_current].entries;
    if (index < 0 || index >= list.size())
        return false;
    list.removeAt(index);
    emit entriesChanged();
    emit stateChanged();
    return true;
}

void SheetList::clearEntries() {
    if (m_sheets.at(m_current).entries.isEmpty())
        return;
    m_sheets[m_current].entries.clear();
    emit entriesChanged();
    emit stateChanged();
}

QString SheetList::entryText(int index) const {
    const QList<Entry> &list = m_sheets.at(m_current).entries;
    if (index < 0 || index >= list.size())
        return {};
    return list.at(index).expression + QStringLiteral(" = ") + list.at(index).result;
}

QString SheetList::render(const QList<Entry> &entries, int format) const {
    const Format kind = Format(format);
    QList<NotepadExport::Row> rows;
    for (const Entry &entry : entries)
        rows.append({entry.expression, entry.result, entry.note});
    QString out = NotepadExport::render(rows, kind, Titles);
    if (!m_withPlans)
        return out;
    // The plans of the entries that have one, after the table: one table
    // cannot hold both.
    for (int i = 0; i < entries.size(); ++i) {
        const QList<QStringList> plan = planOf(entries.at(i));
        if (plan.isEmpty())
            continue;
        const QString title = QStringLiteral("%1. %2").arg(i + 1).arg(entries.at(i).expression);
        switch (kind) {
        case Format::Text:
            out += QLatin1Char('\n') + title + QLatin1Char('\n') + planAsText(plan);
            break;
        case Format::Markdown:
            out += QStringLiteral("\n**") + NotepadExport::markdownText(title) + QStringLiteral("**\n\n")
                   + planAsMarkdown(plan);
            break;
        case Format::Csv:
            out += QStringLiteral("\r\n") + NotepadExport::csvField(title) + QStringLiteral("\r\n") + planAsCsv(plan);
            break;
        }
    }
    return out;
}

QString SheetList::exportText(const QString &format) const {
    return render(m_sheets.at(m_current).entries, int(NotepadExport::formatOf(format)));
}

QString SheetList::writeFile(const QUrl &file, const QString &text) const {
    if (!file.isLocalFile() || file.toLocalFile().isEmpty())
        return QStringLiteral("Could not save: choose a file on this computer");
    const QString path = file.toLocalFile();
    const QString name = QFileInfo(path).fileName();
    // Whole or not at all: a file that was there stays until the new one
    // is written.
    QSaveFile out(path);
    const QByteArray data = text.toUtf8();
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return QStringLiteral("Could not save “%1”: %2").arg(name, out.errorString());
    return {};
}

QString SheetList::saveExport(const QUrl &file) const {
    const QString name = QFileInfo(file.toLocalFile()).fileName();
    return writeFile(file, render(m_sheets.at(m_current).entries, int(NotepadExport::formatForFile(name))));
}

QString SheetList::exportAllText() const {
    QString out;
    for (const Sheet &sheet : m_sheets) {
        if (sheet.entries.isEmpty())
            continue;
        if (!out.isEmpty())
            out += QLatin1Char('\n');
        out += NotepadExport::markdownHeading(sheet.title) + render(sheet.entries, int(Format::Markdown));
    }
    return out;
}

QString SheetList::saveAllExport(const QUrl &file) const {
    return writeFile(file, exportAllText());
}

bool SheetList::fileExists(const QUrl &file) const {
    return file.isLocalFile() && QFileInfo::exists(file.toLocalFile());
}

QJsonObject SheetList::saveState() const {
    QJsonArray sheets;
    for (const Sheet &sheet : m_sheets) {
        QJsonArray entries;
        for (const Entry &entry : sheet.entries)
            entries.append(entryToJson(entry));
        sheets.append(QJsonObject {{QStringLiteral("title"), sheet.title}, {QStringLiteral("entries"), entries}});
    }
    QJsonObject state {{QStringLiteral("sheets"), sheets}, {QStringLiteral("current"), m_current}};
    if (m_withPlans)
        state.insert(QStringLiteral("withPlans"), true);
    return state;
}

void SheetList::restoreState(const QJsonObject &state) {
    m_sheets.clear();
    m_closed.clear();
    const QJsonArray sheets = state.value(QStringLiteral("sheets")).toArray();
    for (const QJsonValue &value : sheets) {
        if (!value.isObject() || (!tabs() && !m_sheets.isEmpty()))
            continue;
        const QJsonObject o = value.toObject();
        Sheet sheet;
        sheet.title = cleanTitle(o.value(QStringLiteral("title")).toString());
        for (const QJsonValue &item : o.value(QStringLiteral("entries")).toArray()) {
            if (!item.isObject())
                continue;
            const QJsonObject e = item.toObject();
            Entry entry;
            entry.expression = withoutEquals(e.value(QStringLiteral("expression")).toString());
            entry.result = e.value(QStringLiteral("result")).toString().trimmed();
            entry.note = e.value(QStringLiteral("note")).toString().trimmed();
            entry.calculation = e.value(QStringLiteral("calculation")).toInt(-1);
            if (entry.calculation < -1 || entry.calculation >= Finance::CalculationCount)
                entry.calculation = -1;
            if (entry.calculation >= 0)
                entry.inputs = e.value(QStringLiteral("inputs")).toObject().toVariantMap();
            if (entry.expression.isEmpty() || entry.result.isEmpty())
                continue;
            sheet.entries.append(entry);
        }
        while (sheet.entries.size() > maxEntries())
            sheet.entries.removeFirst();
        m_sheets.append(sheet);
    }
    // Titles last, so a free "Sheet N" sees every title that was read.
    for (Sheet &sheet : m_sheets)
        if (sheet.title.isEmpty())
            sheet.title = freeTitle();
    if (m_sheets.isEmpty())
        m_sheets.append({QStringLiteral("Sheet 1"), {}});
    m_current = qBound(0, state.value(QStringLiteral("current")).toInt(), int(m_sheets.size()) - 1);
    const bool plans = state.value(QStringLiteral("withPlans")).toBool();
    const bool plansChanged = plans != m_withPlans;
    m_withPlans = plans;
    emit sheetsChanged();
    emit entriesChanged();
    if (plansChanged)
        emit withPlansChanged();
}
