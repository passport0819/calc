#pragma once

// Runs "calc --ai-verify-list" or "calc --ai-bench" (see aibench.cpp) and
// returns the exit code, or -1 when neither was asked for.
int runAiCommand(int argc, char *argv[]);
