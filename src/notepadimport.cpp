#include "notepadimport.h"

#include <QStringDecoder>

namespace NotepadImport {

namespace {

const QString &lineHeader() {
    static const QString h = QStringLiteral("| Line | Result |");
    return h;
}
const QString &lineHeaderWithNote() {
    static const QString h = QStringLiteral("| Line | Result | Note |");
    return h;
}

// The text of a code span NotepadExport::markdownCode wrote; nothing when
// the cell is not one.
std::optional<QString> codeSpan(const QString &cell) {
    if (cell.isEmpty())
        return QString();
    int fence = 0;
    while (fence < cell.size() && cell.at(fence) == QLatin1Char('`'))
        ++fence;
    if (fence == 0 || cell.size() < 2 * fence + 1)
        return std::nullopt;
    const QString marks(fence, QLatin1Char('`'));
    if (!cell.endsWith(marks) || cell.at(cell.size() - fence - 1) == QLatin1Char('`'))
        return std::nullopt;
    QString inner = cell.mid(fence, cell.size() - 2 * fence);
    // The space markdownCode puts beside a backtick at either end.
    if (inner.size() >= 2 && inner.startsWith(QLatin1Char(' ')) && inner.endsWith(QLatin1Char(' '))) {
        const QString bare = inner.mid(1, inner.size() - 2);
        if (bare.startsWith(QLatin1Char('`')) || bare.endsWith(QLatin1Char('`')))
            inner = bare;
    }
    // Every pipe of the line was written as "\|".
    inner.replace(QStringLiteral("\\|"), QStringLiteral("|"));
    return inner;
}

// The line in the first cell of a table row "| `line` | result |".
std::optional<QString> firstCell(const QString &row) {
    if (!row.startsWith(QStringLiteral("| ")) || !row.endsWith(QStringLiteral(" |")) || row.size() < 4)
        return std::nullopt;
    // The first pipe not written as "\|" ends the cell.
    for (int i = 2; i < row.size(); ++i) {
        if (row.at(i) != QLatin1Char('|') || row.at(i - 1) == QLatin1Char('\\'))
            continue;
        if (row.at(i - 1) != QLatin1Char(' '))
            return std::nullopt;
        return codeSpan(row.mid(2, i - 3));
    }
    return std::nullopt;
}

// A table from `at`: its header, the line under it and its rows, up to an
// empty line or the end. Moves `at` behind it.
std::optional<QStringList> table(const QStringList &lines, int &at) {
    if (at + 1 >= lines.size())
        return std::nullopt;
    const QString &header = lines.at(at);
    const QString &rule = lines.at(at + 1);
    const bool plain = header == lineHeader() && rule == QStringLiteral("| --- | ---: |");
    const bool noted = header == lineHeaderWithNote() && rule == QStringLiteral("| --- | ---: | --- |");
    if (!plain && !noted)
        return std::nullopt;
    at += 2;
    QStringList out;
    while (at < lines.size() && !lines.at(at).isEmpty()) {
        const std::optional<QString> line = firstCell(lines.at(at));
        if (!line)
            return std::nullopt;
        out << *line;
        ++at;
    }
    return out;
}

QString unescapeHeading(const QString &text) {
    static const QString escaped = QStringLiteral("\\`*_[]<>#|~");
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\\') && i + 1 < text.size() && escaped.contains(text.at(i + 1)))
            ++i;
        out += text.at(i);
    }
    return out;
}

// The last run of two or more spaces in text, with text on both sides:
// its start and end; false for none.
bool lastGap(const QString &text, int *start, int *end) {
    const int at = int(text.lastIndexOf(QStringLiteral("  ")));
    if (at <= 0)
        return false;
    int s = at;
    while (s > 0 && text.at(s - 1) == QLatin1Char(' '))
        --s;
    const int e = at + 2;
    if (s == 0 || e >= text.size() || text.left(s).trimmed().isEmpty())
        return false;
    *start = s;
    *end = e;
    return true;
}

} // namespace

std::optional<QString> decode(const QByteArray &data, QString *error) {
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8.decode(data);
    if (utf8.hasError()) {
        if (error)
            *error = QStringLiteral("not a UTF-8 text file");
        return std::nullopt;
    }
    if (text.contains(QChar(0))) {
        if (error)
            *error = QStringLiteral("not a text file");
        return std::nullopt;
    }
    if (text.startsWith(QChar(0xfeff)))
        text.remove(0, 1);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    // As the editor hands the text back (QTextDocument::toPlainText): a
    // no-break space is a space, a line or paragraph separator a line
    // break. Otherwise the first keystroke would make the file's lines look
    // changed and send them to the AI (internal review I-01).
    text.replace(QChar(0x00a0), QLatin1Char(' '));
    text.replace(QChar(0x2028), QLatin1Char('\n'));
    text.replace(QChar(0x2029), QLatin1Char('\n'));
    return text;
}

std::optional<QStringList> markdownLines(const QString &text) {
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.constLast().isEmpty())
        lines.removeLast();
    if (lines.isEmpty())
        return std::nullopt;
    int at = 0;
    // "Save as …": one table and nothing else.
    if (!lines.constFirst().startsWith(QStringLiteral("## "))) {
        std::optional<QStringList> rows = table(lines, at);
        if (!rows || at != lines.size())
            return std::nullopt;
        return rows;
    }
    // "Save all sheets as …": "## title", an empty line, a table; an
    // empty line between two sheets. Each title comes back as a comment.
    QStringList out;
    while (at < lines.size()) {
        if (!out.isEmpty()) {
            if (!lines.at(at).isEmpty())
                return std::nullopt;
            ++at;
            out << QString();
        }
        if (at + 1 >= lines.size() || !lines.at(at).startsWith(QStringLiteral("## ")) || !lines.at(at + 1).isEmpty())
            return std::nullopt;
        out << QStringLiteral("# ") + unescapeHeading(lines.at(at).mid(3));
        at += 2;
        std::optional<QStringList> rows = table(lines, at);
        if (!rows)
            return std::nullopt;
        out << *rows;
    }
    return out;
}

std::optional<Split> split(const QString &row) {
    int start = 0, end = 0;
    // "line  result  (note)": the note first, when what is left still has
    // a result in it.
    if (row.endsWith(QLatin1Char(')'))) {
        const int open = int(row.lastIndexOf(QStringLiteral("  (")));
        if (open > 0) {
            const QString rest = row.left(open);
            if (lastGap(rest, &start, &end))
                return Split{rest.left(start), rest.mid(end), row.mid(open + 3, row.size() - open - 4)};
        }
    }
    if (!lastGap(row, &start, &end))
        return std::nullopt;
    return Split{row.left(start), row.mid(end), QString()};
}

} // namespace NotepadImport
