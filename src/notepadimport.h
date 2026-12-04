#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

// Reading a file back into the notepad ("Open …", since 0.13.0, E15).
//
// Only a text file: at most MaxBytes, valid UTF-8, no NUL character. A file
// calc wrote itself with "Save as …" or "Save all sheets as …" comes back
// as the lines that were typed, without the results calc wrote beside them:
//   Markdown  the table "| Line | Result |" (and "| Note |"), the line a
//             code span in its first cell; "Save all" puts "## title" over
//             each table, which comes back as a comment line "# title".
//   Text      the line, spaces, the result and maybe "  (note)". Which
//             column is the result is not written down, so the notepad
//             decides by calculating (Notepad::openFile): only a result
//             calc gets again for that line is taken off. split() finds the
//             candidate.
namespace NotepadImport {

constexpr qint64 MaxBytes = 1024 * 1024;
// At most this many lines: each calculated line costs about 2 ms, and a
// small file of short lines would hold the window for minutes (review
// F-009); far more lines would also run past a notepad's reference slots
// (F-008). 5,000 lines hold it up to about 9 s (the user's choice).
constexpr int MaxLines = 5000;
// Finding out whether the column beside a line calc asks about is calc's
// result tries the answers, and each try goes through the sheet once. With
// a question in every row that held the window for minutes (review
// calc-2026-12-03-reaudit F-020: 2,000 rows 66 s). The tries of one file
// may go through this many lines in all (measured: 1,000 to 5,000 such
// rows open in 5 to 6 s); a row beyond that keeps its column, like a row
// whose answers do not give it.
constexpr qint64 MaxAnswerTryLines = 500000;

// The text of a file's bytes, with line breaks as '\n', no byte order mark
// and no-break spaces as spaces (as the editor gives text back); nothing,
// with *error set, when it is not UTF-8 text.
std::optional<QString> decode(const QByteArray &data, QString *error);

// The lines typed, when the text is a Markdown file calc wrote (one table,
// or "## title" sections of tables); nothing for any other text.
std::optional<QStringList> markdownLines(const QString &text);

// A line of calc's text export, taken apart: what was typed, the result
// and the note in parentheses. Nothing when the line cannot be one with a
// result (no run of two spaces between a text and something after it).
struct Split {
    QString line;
    QString result;
    QString note;
};
std::optional<Split> split(const QString &row);

} // namespace NotepadImport
