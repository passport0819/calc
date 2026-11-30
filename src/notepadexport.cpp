#include "notepadexport.h"

#include <QVariantMap>

namespace NotepadExport {

namespace {

// The widest the first column of the text form gets; a longer line simply
// pushes its own result further right.
constexpr int MaxTextColumn = 60;

bool anyNote(const QList<Row> &rows) {
    for (const Row &row : rows)
        if (!row.note.isEmpty())
            return true;
    return false;
}

} // namespace

QString markdownCode(const QString &text) {
    if (text.isEmpty())
        return {};
    // A code span holds anything; its fence must be longer than the longest
    // run of backticks inside, and a pipe would still end the table cell.
    int longest = 0, run = 0;
    for (const QChar c : text) {
        run = c == QLatin1Char('`') ? run + 1 : 0;
        longest = qMax(longest, run);
    }
    const QString fence(longest + 1, QLatin1Char('`'));
    QString inner = text;
    inner.replace(QLatin1Char('|'), QStringLiteral("\\|"));
    // A span that begins or ends with a backtick needs a space beside it.
    const bool pad = text.startsWith(QLatin1Char('`')) || text.endsWith(QLatin1Char('`'));
    return fence + (pad ? QStringLiteral(" ") : QString()) + inner + (pad ? QStringLiteral(" ") : QString()) + fence;
}

QString markdownText(const QString &text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        if (QStringLiteral("\\|*_`<>[]#~").contains(c))
            out += QLatin1Char('\\');
        out += c;
    }
    return out;
}

QString csvField(const QString &text) {
    QString field = text;
    // Nothing a spreadsheet would run: see the header.
    if (!field.isEmpty() && QStringLiteral("=+-@\t\r").contains(field.at(0)))
        field.prepend(QLatin1Char('\''));
    const bool quote = field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"'))
                       || field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'))
                       || field.startsWith(QLatin1Char(' ')) || field.endsWith(QLatin1Char(' '));
    if (!quote)
        return field;
    field.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + field + QLatin1Char('"');
}

QString markdownHeading(const QString &title) {
    QString out;
    for (const QChar c : title) {
        if (QStringLiteral("\\`*_[]<>#|~").contains(c))
            out += QLatin1Char('\\');
        out += c;
    }
    return QStringLiteral("## ") + out + QStringLiteral("\n\n");
}

Format formatOf(const QString &name) {
    const QString lower = name.toLower();
    return lower == QLatin1String("markdown") ? Format::Markdown
           : lower == QLatin1String("csv")    ? Format::Csv
                                              : Format::Text;
}

Format formatForFile(const QString &fileName) {
    const QString lower = fileName.toLower();
    return lower.endsWith(QLatin1String(".md")) || lower.endsWith(QLatin1String(".markdown")) ? Format::Markdown
           : lower.endsWith(QLatin1String(".csv"))                                          ? Format::Csv
                                                                                            : Format::Text;
}

QList<Row> rows(const QStringList &texts, const QVariantList &lines) {
    QList<Row> out;
    for (int i = 0; i < texts.size(); ++i) {
        Row row;
        row.line = texts.at(i);
        // Only a finished result: "partial" is pale in the window because
        // the line is not done, and everything else has no number at all.
        const QVariantMap map = i < lines.size() ? lines.at(i).toMap() : QVariantMap();
        if (map.value(QStringLiteral("state")).toString() == QLatin1String("ok")) {
            row.result = map.value(QStringLiteral("result")).toString();
            QStringList notes;
            if (map.value(QStringLiteral("ai")).toBool() && !map.value(QStringLiteral("aiLine")).toString().isEmpty())
                notes << QStringLiteral("AI read as: %1").arg(map.value(QStringLiteral("aiLine")).toString());
            if (const QString rates = map.value(QStringLiteral("rates")).toString(); !rates.isEmpty()) {
                const QString state = map.value(QStringLiteral("ratesState")).toString();
                notes << (state.isEmpty() ? rates : rates + QStringLiteral(", ") + state);
            }
            row.note = notes.join(QStringLiteral("; "));
        }
        out << row;
    }
    while (!out.isEmpty() && out.constLast().line.trimmed().isEmpty())
        out.removeLast();
    return out;
}

QString render(const QList<Row> &rows, Format format) {
    return render(rows, format, {QStringLiteral("Line"), QStringLiteral("Result"), QStringLiteral("Note")});
}

QString render(const QList<Row> &rows, Format format, const QStringList &titles) {
    const QString first = titles.value(0), second = titles.value(1), third = titles.value(2);
    QString out;
    const bool notes = anyNote(rows);
    switch (format) {
    case Format::Text: {
        int width = 0;
        for (const Row &row : rows)
            if (!row.result.isEmpty())
                width = qMax(width, int(row.line.size()));
        width = qMin(width, MaxTextColumn);
        for (const Row &row : rows) {
            QString text = row.line;
            if (!row.result.isEmpty()) {
                text = text.leftJustified(width) + QStringLiteral("  ") + row.result;
                if (!row.note.isEmpty())
                    text += QStringLiteral("  (") + row.note + QLatin1Char(')');
            }
            // No spaces left hanging at the end of a line.
            while (text.endsWith(QLatin1Char(' ')))
                text.chop(1);
            out += text + QLatin1Char('\n');
        }
        break;
    }
    case Format::Markdown: {
        out += notes ? QStringLiteral("| %1 | %2 | %3 |\n| --- | ---: | --- |\n").arg(first, second, third)
                     : QStringLiteral("| %1 | %2 |\n| --- | ---: |\n").arg(first, second);
        for (const Row &row : rows) {
            out += QStringLiteral("| ") + markdownCode(row.line) + QStringLiteral(" | ") + markdownText(row.result);
            if (notes)
                out += QStringLiteral(" | ") + markdownText(row.note);
            out += QStringLiteral(" |\n");
        }
        break;
    }
    case Format::Csv: {
        out += notes ? csvField(first) + QLatin1Char(',') + csvField(second) + QLatin1Char(',') + csvField(third)
                           + QStringLiteral("\r\n")
                     : csvField(first) + QLatin1Char(',') + csvField(second) + QStringLiteral("\r\n");
        for (const Row &row : rows) {
            out += csvField(row.line) + QLatin1Char(',') + csvField(row.result);
            if (notes)
                out += QLatin1Char(',') + csvField(row.note);
            out += QStringLiteral("\r\n");
        }
        break;
    }
    }
    return out;
}

} // namespace NotepadExport
