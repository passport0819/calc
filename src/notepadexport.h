#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantList>

// A notepad with its results as text for other programs (since 0.10.0):
// "Copy with results" and "Save as …" in the notepad's menu.
//
// Only what the window shows as a finished result goes into the result
// column: a line that is an error, a question, still being asked about or
// half typed has none, so a file never holds a number the notepad did not
// stand behind. Notes and comments stay as text. A result the AI fallback
// read, and one calculated with exchange rates, says so in a note.
namespace NotepadExport {

enum class Format { Text, Markdown, Csv };

// "text", "markdown" or "csv"; anything else is Text.
Format formatOf(const QString &name);
// The format a file name asks for by its ending: ".md" and ".markdown" are
// Markdown, ".csv" is CSV, everything else Text.
Format formatForFile(const QString &fileName);

struct Row {
    QString line;   // as typed
    QString result; // as shown, or empty
    QString note;   // "AI read as: …", "ECB rates of Nov 13, 2026", or empty
};

// One row per line of the notepad (texts and the maps of Notepad::lines()
// side by side); empty lines at the end are left out.
QList<Row> rows(const QStringList &texts, const QVariantList &lines);

// Text: the lines with their results in a second column, a note in
// parentheses behind it.
// Markdown: a table "Line | Result" (and "Note" when a row has one), the
// line as code so nothing in it is taken for formatting.
// CSV: RFC 4180 (comma, quotes doubled, CRLF), UTF-8, a header row. A field
// that starts with =, +, -, @, a tab or a carriage return gets an apostrophe
// in front, so a spreadsheet shows it as text instead of running it as a
// formula ("+ 20 %" stays what was typed).
QString render(const QList<Row> &rows, Format format);
// The same with other column titles (0.12.0: "Calculation", "Result",
// "Note" for the lists of the other modes).
QString render(const QList<Row> &rows, Format format, const QStringList &titles);

// The pieces, for the lists of the other modes (SheetList):
// text as a Markdown code span that may stand in a table cell,
QString markdownCode(const QString &text);
// text with Markdown's own characters escaped,
QString markdownText(const QString &text);
// a title as a "## " heading (with the empty line after it),
QString markdownHeading(const QString &title);
// one CSV field (quoted when needed, a formula start defused).
QString csvField(const QString &text);

} // namespace NotepadExport
