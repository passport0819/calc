#pragma once

#include <QString>

// Runs "calc --ai-verify-list" or "calc --ai-bench" (see aibench.cpp) and
// returns the exit code, or -1 when neither was asked for.
int runAiCommand(int argc, char *argv[]);

// The verdict calc --ai-bench and --ai-rejudge give one model answer (with
// placeholders) to a sentence of the test list: "hit", "number-only",
// "extra-unit", "wrong", "declined", "correct-decline" or "question"; why
// says what refused it. Calculates with a notepad whose settings live in
// dir. For the tests: the bench judges as the notepad does.
QString aiBenchVerdict(const QString &dir, const QString &sentence, const QString &expected, const QString &answer,
                       QString *why = nullptr);
