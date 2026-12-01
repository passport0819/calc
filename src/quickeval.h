#pragma once

#include <QString>

// 0.13.0 (E17): calculating without a window, for the desktop search.
//
// "calc --eval <text>" calculates <text> the way a notepad sheet does (one
// line, or several separated by newlines; the last line's result is
// printed) and exits 0, or prints why not to stderr and exits 1.
// "calc --quick" asks for a calculation in the Omarchy menu's text field,
// shows the result there and copies it on request, until the field is
// left empty.
//
// Neither opens a window, reads or writes the session, goes online or asks
// the AI: exchange rates come from a copy of the rates calc fetched
// before, made in a temporary folder, so nothing of calc's state changes.

namespace QuickEval {

struct Result {
    bool ok = false;
    // The result when ok, otherwise why the text was not calculated.
    QString text;
};

// Calculates text with the rates cached in stateDir (calc's state folder;
// empty: the usual one). Needs a QCoreApplication.
Result evaluate(const QString &text, const QString &stateDir = {});

} // namespace QuickEval

// Runs "--eval" or "--quick" when one of them is among the arguments and
// returns the exit code; -1 when neither is (then nothing was done).
int runQuickCommand(int argc, char *argv[]);
