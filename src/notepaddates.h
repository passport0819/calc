#pragma once

#include <QDate>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QString>

// Dates in a notepad line (since 0.13.0), calculated with the Date mode's
// rules (DateCalc): a date plus or minus days, weeks, months or years is a
// date ("today + 6 weeks", "heute + 3 Tage", "2026-12-24 - 10 days"), a date
// minus a date is a number of days ("2026-12-24 - today"). A date is
// today/heute, tomorrow/morgen, yesterday/gestern, a typed date the user
// answered "a date" for ("1/2/2026" is day/month/year, "12/31/2026"
// month/day/year, "2026-12-24"), or a name of a line whose result is a date.
namespace NotepadDates {

struct Result {
    // The line calculates with a date: what follows is its result or why
    // there is none. Otherwise the line is none of this module's business.
    bool matched = false;
    // The line is a word for a day and nothing else ("heute"): a note,
    // unless it names the line ("deadline = heute").
    bool bareWord = false;
    // The line is still being typed ("today +").
    bool partial = false;
    // Why there is no result ("“today” is a date: add or subtract …").
    QString error;
    // The result: a date, or else a number of days.
    bool isDate = false;
    QDate date;
    qint64 days = 0;
    // The result as calc shows it: "Friday, December 25, 2026", "41 days".
    QString text;
    // What calc read: "2026-11-13 + 6 weeks", "deadline − 2026-11-13".
    QString readAs;
};

// expr: the calculated part of a line, with the references Notepad put in
// for names. dates: reference -> the date its line came to. names:
// reference -> the name as typed (for "read as" and messages). typedDates:
// the line's typed dates were answered "a date". today: the day the words
// count from. choices: the line's answers, for "1.000 Tage" and "1,000 days".
Result evaluate(const QString &expr, const QHash<QString, QDate> &dates, const QHash<QString, QString> &names,
                bool typedDates, QDate today, const QMap<QString, QString> &choices = {});

// The calculated part of a line counts from today: a word for a day
// ("heute", "übermorgen"), a weekday ("nächster Freitag"), "in 3 Tagen",
// "vor 3 Tagen" or "3 days ago". Such a line saved on another day gives
// another result now. names: the names the file defines above; they hold
// their own lines' values, also when spelled like a weekday.
bool countsFromToday(const QString &part, const QSet<QString> &names = {});

} // namespace NotepadDates
