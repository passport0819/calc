#include "quickeval.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QVariantMap>

#include <cstdio>

#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"

namespace {

// A line may take longer here than while typing: nobody waits for the
// next key, and a line that runs out of time is not tried again.
constexpr int EvalTimeLimitMs = 3000;

QString defaultStateDir() {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/calc");
}

void print(FILE *stream, const QString &text) {
    std::fputs(text.toUtf8().constData(), stream);
    std::fputc('\n', stream);
    std::fflush(stream);
}

// The Omarchy menu and the clipboard, replaceable for the tests.
QString menuCommand() {
    const QString command = qEnvironmentVariable("CALC_QUICK_MENU");
    return command.isEmpty() ? QStringLiteral("omarchy") : command;
}

QString copyCommand() {
    const QString command = qEnvironmentVariable("CALC_QUICK_COPY");
    return command.isEmpty() ? QStringLiteral("wl-copy") : command;
}

// Runs a command and returns what it printed, without the last newline;
// a null string when it was cancelled (Esc ends the menu with an exit code)
// and *broken set when it could not run at all or crashed (review F-013).
QString ask(const QString &program, const QStringList &arguments, bool *broken) {
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    process.start(program, arguments);
    if (!process.waitForStarted() || !process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit) {
        *broken = true;
        return {};
    }
    if (process.exitCode() != 0)
        return {};
    QString out = QString::fromUtf8(process.readAllStandardOutput());
    while (out.endsWith(QLatin1Char('\n')) || out.endsWith(QLatin1Char('\r')))
        out.chop(1);
    return out.isNull() ? QString(QLatin1String("")) : out;
}

bool copy(const QString &text) {
    QProcess process;
    process.start(copyCommand(), {});
    if (!process.waitForStarted())
        return false;
    process.write(text.toUtf8());
    process.closeWriteChannel();
    return process.waitForFinished(5000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

int quick() {
    const QString copyChoice = QStringLiteral("Copy result");
    const QString againChoice = QStringLiteral("Calculate again");
    bool broken = false;
    const auto noMenu = [] {
        print(stderr, QStringLiteral("calc: cannot show the Omarchy menu (%1)").arg(menuCommand()));
        return 1;
    };
    for (;;) {
        const QString input = ask(menuCommand(), {QStringLiteral("menu"), QStringLiteral("input"),
                                                   QStringLiteral("Calculate")},
                                  &broken);
        if (broken)
            return noMenu();
        if (input.trimmed().isEmpty())
            return 0;
        const QuickEval::Result result = QuickEval::evaluate(input);
        const QString shown = result.ok ? input.trimmed() + QStringLiteral(" = ") + result.text : result.text;
        QStringList options{shown};
        if (result.ok)
            options << copyChoice;
        options << againChoice;
        const QString choice = ask(menuCommand(), QStringList{QStringLiteral("menu"), QStringLiteral("select"),
                                                              QStringLiteral("Result")}
                                                      + options,
                                   &broken);
        if (broken)
            return noMenu();
        if (choice == copyChoice || (result.ok && choice == shown)) {
            if (!copy(result.text)) {
                print(stderr, QStringLiteral("calc: could not copy the result"));
                return 1;
            }
            return 0;
        }
        if (choice != againChoice)
            return 0;
    }
}

} // namespace

QuickEval::Result QuickEval::evaluate(const QString &text, const QString &stateDir) {
    // The rates calc fetched before, copied: the table writes the files
    // libqalculate reads next to its cache, and that must not be calc's.
    QTemporaryDir work;
    if (!work.isValid())
        return {false, QStringLiteral("cannot create a temporary folder")};
    const QString from = stateDir.isEmpty() ? defaultStateDir() : stateDir;
    for (const QString &name : {QStringLiteral("rates.json"), QStringLiteral("rates-market.json")})
        if (QFile::exists(from + QLatin1Char('/') + name))
            QFile::copy(from + QLatin1Char('/') + name, work.filePath(name));
    // Never started: no fetch, the cached (or shipped) rates only.
    RateTable rates(work.path(), {}, {}, QStringLiteral("/usr/share/qalculate"), RateTable::StartLater);
    // Its own time limit, put back however this ends (review F-005).
    const int limitBefore = Qalc::currentTimeLimit();
    Qalc::setTimeLimit(EvalTimeLimitMs);
    const auto putBack = qScopeGuard([limitBefore] { Qalc::setTimeLimit(limitBefore); });
    // Settings and AI answers of a folder of its own, which is empty: no
    // AI, and nothing of the window's notepad is read.
    Notepad notepad(work.filePath(QStringLiteral("settings.json")));
    notepad.setAiCacheKept(false);
    QString input = text;
    input.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    // Trailing lines with nothing but spaces are no calculation (I-06).
    QStringList rows = input.split(QLatin1Char('\n'));
    while (!rows.isEmpty() && rows.constLast().trimmed().isEmpty())
        rows.removeLast();
    input = rows.join(QLatin1Char('\n'));
    if (input.trimmed().isEmpty())
        return {false, QStringLiteral("nothing to calculate")};
    notepad.setText(input);
    const QVariantList lines = notepad.lines();
    const QVariantMap line = lines.isEmpty() ? QVariantMap() : lines.constLast().toMap();
    const QString state = line.value(QStringLiteral("state")).toString();
    if (state == QLatin1String("ok"))
        return {true, line.value(QStringLiteral("result")).toString()};
    // A line with two readings ("1,000", "2026-12-24 - 10 days"): the
    // notepad asks which is meant, which a command line cannot.
    if (state == QLatin1String("question"))
        return {false, QStringLiteral("this can be read two ways; calc's notepad asks which is meant")};
    QString message = line.value(QStringLiteral("message")).toString();
    if (message.isEmpty())
        message = line.value(QStringLiteral("outOfTime")).toBool() ? QStringLiteral("this takes too long")
                                                                    : QStringLiteral("cannot calculate this");
    return {false, message};
}

int runQuickCommand(int argc, char *argv[]) {
    int evalAt = -1;
    bool quickWanted = false;
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "--eval" && evalAt < 0)
            evalAt = i;
        else if (QByteArray(argv[i]) == "--quick")
            quickWanted = true;
    }
    if (evalAt < 0 && !quickWanted)
        return -1;
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("calc"));
    if (evalAt >= 0) {
        if (evalAt + 1 >= argc) {
            print(stderr, QStringLiteral("usage: calc --eval \"<calculation>\""));
            return 1;
        }
        const QuickEval::Result result = QuickEval::evaluate(QString::fromLocal8Bit(argv[evalAt + 1]));
        print(result.ok ? stdout : stderr, result.ok ? result.text : QStringLiteral("calc: ") + result.text);
        return result.ok ? 0 : 1;
    }
    return quick();
}
