// Command line tools for the AI fallback, used to measure models before one
// is chosen and to check the test list (tests/ai/sentences.tsv):
//
//   calc --ai-verify-list FILE
//       Every expected expression must be calculated by calc itself, and
//       says which sentences calc already understands without AI.
//   calc --ai-bench FILE --model ID [--runs N] [--reasoning default|low|off] [--no-temperature] [--limit N]
//        [--timeout MS] [--form expression|convert] [--out FILE.jsonl]
//       Sends every sentence (masked: numbers are placeholders) to the model
//       at OpenRouter, calculates the answer with calc, compares it with the
//       expected result and prints one JSON line per request. The key comes
//       from the keyring (AiKey) and is never printed.
//
//   calc --ai-rejudge IN.jsonl [--list FILE] [--out OUT.jsonl]
//       Judges the answers of an earlier --ai-bench run again with today's
//       checks and calc, without asking any model (nothing goes out); with
//       --list, against the expected calculations of today's test list.
//
// All work on a copy of calc's cached exchange rates in a temporary
// directory and never touch calc's settings or session.

#include "aibench.h"

#include "aihelper.h"
#include "aikey.h"
#include "notepad.h"
#include "ratetable.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>

#include <cmath>
#include <cstdio>

namespace {

struct Row {
    QString category;
    QString lang;
    QString sentence;
    QString expected;
};

QList<Row> readList(const QString &path, QString *error) {
    QList<Row> rows;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QStringLiteral("cannot read %1").arg(path);
        return rows;
    }
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine();
        if (line.trimmed().isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() < 3) {
            *error = QStringLiteral("bad line: %1").arg(line);
            return {};
        }
        rows << Row{cols.at(0), cols.at(1), cols.at(2), cols.size() > 3 ? cols.at(3).trimmed() : QString()};
    }
    return rows;
}

// Calculates one line as the notepad does, alone on its pad.
class LineCalculator {
    // Answers to calc's questions as the owner gave them: "1,000" is one,
    // "1.200" is a thousand two hundred.
    static QString seed(const QString &dir) {
        const QString path = dir + QStringLiteral("/settings.json");
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(R"({"version": 1, "freetext": {"always": {"comma3": "decimal", "dot3": "thousands"}}})");
        return path;
    }

public:
    explicit LineCalculator(const QString &dir) : m_pad(seed(dir)) {}
    QVariantMap evaluate(const QString &line) {
        m_pad.setText(line);
        const QVariantList lines = m_pad.lines();
        return lines.isEmpty() ? QVariantMap() : lines.first().toMap();
    }

private:
    Notepad m_pad;
};

// "1,234.5 EUR" -> 1234.5 and "EUR"; false when the text holds no number.
bool splitResult(const QString &text, double *value, QString *unit) {
    static const QRegularExpression re(QStringLiteral("^\\s*([-−]?[\\d,]*\\.?\\d+(?:[eE][-+]?\\d+)?)\\s*(.*)$"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch())
        return false;
    QString number = m.captured(1);
    number.remove(QLatin1Char(','));
    number.replace(QChar(0x2212), QLatin1Char('-'));
    bool ok = false;
    *value = number.toDouble(&ok);
    *unit = m.captured(2).trimmed();
    return ok;
}

bool currencyUnit(const QString &unit) {
    static const QRegularExpression code(QStringLiteral("^[A-Z]{3}$"));
    return code.match(unit).hasMatch() || unit == QStringLiteral("€") || unit == QStringLiteral("$");
}

// Same result: the same number (to 9 significant digits, or to the cent
// when money is involved, which calc rounds commercially) and the same unit,
// where a currency on only one side counts as the same (it only labels).
enum class Same { No, Yes, NumberOnly, ExtraUnit };

// NumberOnly: the right number, but the unit asked for is missing.
// ExtraUnit: the right number with a unit the expected result does not have
// ("2.7 €/kg" for "price per kg", "475 h·€"): right on screen, odd label.
Same compareResults(const QVariantMap &got, const QVariantMap &expected);

bool sameResult(const QVariantMap &a, const QVariantMap &b) {
    if (a.value("state") != QStringLiteral("ok") || b.value("state") != QStringLiteral("ok"))
        return false;
    double va = 0, vb = 0;
    QString ua, ub;
    const QString na = a.value("number").toString(), nb = b.value("number").toString();
    if (!na.isEmpty() && !nb.isEmpty()) {
        va = na.toDouble();
        vb = nb.toDouble();
    } else if (!splitResult(a.value("result").toString(), &va, &ua) ||
               !splitResult(b.value("result").toString(), &vb, &ub)) {
        return a.value("result") == b.value("result");
    }
    const bool money = currencyUnit(ua) || currencyUnit(ub);
    if (ua != ub && !(ua.isEmpty() && currencyUnit(ub)) && !(ub.isEmpty() && currencyUnit(ua)))
        return false;
    const double scale = std::max({std::fabs(va), std::fabs(vb), 1e-300});
    if (std::fabs(va - vb) <= scale * 1e-9)
        return true;
    return money && std::fabs(va - vb) <= 0.0051;
}

Same compareResults(const QVariantMap &got, const QVariantMap &expected) {
    if (sameResult(got, expected))
        return Same::Yes;
    double vg = 0, ve = 0;
    QString ug, ue;
    if (got.value("state") == QStringLiteral("ok") && splitResult(got.value("result").toString(), &vg, &ug) &&
        splitResult(expected.value("result").toString(), &ve, &ue) && ug.isEmpty() && !ue.isEmpty() &&
        std::fabs(vg - ve) <= std::max(std::fabs(ve), 1e-300) * 1e-9)
        return Same::NumberOnly;
    if (got.value("state") == QStringLiteral("ok") && splitResult(got.value("result").toString(), &vg, &ug) &&
        splitResult(expected.value("result").toString(), &ve, &ue) && !ug.isEmpty() && ue.isEmpty() &&
        std::fabs(vg - ve) <= std::max(std::fabs(ve), 1e-300) * 1e-9 + 0.0051 * currencyUnit(ug))
        return Same::ExtraUnit;
    return Same::No;
}

void out(const QString &text) {
    std::fputs(text.toUtf8().constData(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

// A private copy of calc's cached rates, so nothing of calc's own state
// is written.
QString prepareRates(QTemporaryDir &dir) {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + QStringLiteral("/.local/state");
    for (const QString &name : {QStringLiteral("rates.json"), QStringLiteral("rates-market.json")})
        QFile::copy(state + QStringLiteral("/calc/") + name, dir.filePath(name));
    return dir.path();
}

int verifyList(const QString &path) {
    QString error;
    const QList<Row> rows = readList(path, &error);
    if (!error.isEmpty()) {
        out(error);
        return 2;
    }
    QTemporaryDir dir;
    RateTable rates(prepareRates(dir), QUrl::fromLocalFile(dir.filePath("none")),
                    QUrl::fromLocalFile(dir.filePath("none")), QStringLiteral("/usr/share/qalculate"),
                    RateTable::StartLater);
    LineCalculator calc(dir.path());
    int bad = 0, known = 0, math = 0;
    for (const Row &r : rows) {
        const QVariantMap own = calc.evaluate(r.sentence);
        if (own.value("state") == QStringLiteral("ok")) {
            ++known;
            out(QStringLiteral("CALC UNDERSTANDS ALREADY\t%1\t-> %2").arg(r.sentence, own.value("result").toString()));
        }
        if (r.expected.isEmpty())
            continue;
        ++math;
        const QVariantMap e = calc.evaluate(r.expected);
        if (e.value("state") != QStringLiteral("ok")) {
            ++bad;
            out(QStringLiteral("EXPECTED FAILS\t%1\t%2\t%3 %4")
                    .arg(r.sentence, r.expected, e.value("state").toString(), e.value("message").toString()));
        }
    }
    out(QStringLiteral("rows %1, calculations %2, expected failing %3, understood without AI %4")
            .arg(rows.size()).arg(math).arg(bad).arg(known));
    if (bad == 0)
        out(QStringLiteral("all expected expressions evaluate"));
    return bad == 0 ? 0 : 1;
}

// hit: same result as expected; wrong: a result, but another one (the
// worst case); declined: no result (or rightly none for a line that is no
// calculation); question: calc asks back; fault: the request failed.
void judge(LineCalculator &calc, const QString &expected, const Ai::Masked &m, AiClient::Status status,
           const QString &expression, const QString &detail, QString *verdictOut, QString *lineOut, QString *whyOut,
           QString *gotOut) {
    QString verdict, line, why, got;
    if (status == AiClient::Ok) {
        // The notepad's own checks (numbers, names, a typed minus, no label,
        // name or comment), so the verdict is what the notepad would show.
        // A sentence of the list stands alone: no names are sent with it.
        QString refused;
        line = Notepad::aiAnswerLine(expression, m, {}, {}, &refused);
        if (line.isEmpty()) {
            verdict = expected.isEmpty() ? "correct-decline" : "declined";
            why = refused;
        } else {
            const QVariantMap result = calc.evaluate(line);
            got = result.value("result").toString();
            if (result.value("state") == QStringLiteral("question")) {
                verdict = "question";
            } else if (result.value("state") != QStringLiteral("ok")) {
                verdict = expected.isEmpty() ? "correct-decline" : "declined";
                why = QStringLiteral("calc: %1 %2").arg(result.value("state").toString(), result.value("message").toString());
            } else if (expected.isEmpty()) {
                verdict = "wrong"; // a result for a line that is no calculation
            } else {
                const Same same = compareResults(result, calc.evaluate(expected));
                verdict = same == Same::Yes          ? "hit"
                          : same == Same::NumberOnly ? "number-only"
                          : same == Same::ExtraUnit  ? "extra-unit"
                                                     : "wrong";
            }
        }
    } else if (status == AiClient::NotUnderstood) {
        verdict = expected.isEmpty() ? "correct-decline" : "declined";
        // A form calc refused says why; a plain "no" from the model does not.
        if (detail != AiClient::describe(AiClient::NotUnderstood))
            why = detail;
    } else {
        verdict = "fault";
        why = detail;
    }
    *verdictOut = verdict;
    *lineOut = line;
    *whyOut = why;
    *gotOut = got;
}

int rejudge(const QStringList &args) {
    const QString in = args.value(args.indexOf("--ai-rejudge") + 1);
    QFile file(in);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        out(QStringLiteral("cannot read %1").arg(in));
        return 2;
    }
    QFile log;
    const int o = args.indexOf("--out");
    if (o >= 0 && o + 1 < args.size()) {
        log.setFileName(args.at(o + 1));
        if (!log.open(QIODevice::WriteOnly | QIODevice::Text)) {
            out(QStringLiteral("cannot write %1").arg(args.at(o + 1)));
            return 2;
        }
    }
    QTemporaryDir dir;
    RateTable rates(prepareRates(dir), QUrl::fromLocalFile(dir.filePath("none")),
                    QUrl::fromLocalFile(dir.filePath("none")), QStringLiteral("/usr/share/qalculate"),
                    RateTable::StartLater);
    LineCalculator calc(dir.path());
    QHash<QString, QString> expectedNow; // sentence -> expected, from --list
    const int l = args.indexOf("--list");
    if (l >= 0 && l + 1 < args.size()) {
        QString error;
        for (const Row &r : readList(args.at(l + 1), &error))
            expectedNow.insert(r.sentence, r.expected);
        if (!error.isEmpty()) {
            out(error);
            return 2;
        }
    }
    int changed = 0, rows = 0;
    while (!file.atEnd()) {
        const QByteArray raw = file.readLine().trimmed();
        if (raw.isEmpty())
            continue;
        QJsonObject record = QJsonDocument::fromJson(raw).object();
        const QString old = record.value("verdict").toString();
        const QString sentence = record.value("sentence").toString();
        if (expectedNow.contains(sentence))
            record["expected"] = expectedNow.value(sentence);
        const QString expected = record.value("expected").toString();
        // Faults stay as they were measured; a model's "no calculation" is
        // judged against what is expected now.
        if (old != QLatin1String("fault") && record.value("answer").toString().isEmpty()) {
            record["verdict"] = expected.isEmpty() ? "correct-decline" : "declined";
            if (record["verdict"].toString() != old)
                ++changed;
            record["verdictBefore"] = old;
        } else if (old != QLatin1String("fault")) {
            const Ai::Masked m = Ai::mask(record.value("sentence").toString());
            QString verdict, line, why, got;
            judge(calc, expected, m, AiClient::Ok, record.value("answer").toString(), {},
                  &verdict, &line, &why, &got);
            if (verdict != old)
                ++changed;
            record["verdict"] = verdict;
            record["line"] = line;
            record["why"] = why;
            record["result"] = got;
            record["verdictBefore"] = old;
        }
        ++rows;
        const QByteArray json = QJsonDocument(record).toJson(QJsonDocument::Compact);
        if (log.isOpen())
            log.write(json + '\n');
        else
            out(QString::fromUtf8(json));
    }
    out(QStringLiteral("rows %1, verdict changed %2").arg(rows).arg(changed));
    return 0;
}

int bench(const QStringList &args) {
    const QString path = args.value(args.indexOf("--ai-bench") + 1);
    auto option = [&](const QString &name, const QString &fallback = {}) {
        const int i = args.indexOf(name);
        return i >= 0 && i + 1 < args.size() ? args.at(i + 1) : fallback;
    };
    const QString model = option("--model");
    if (model.isEmpty()) {
        out(QStringLiteral("--model is missing"));
        return 2;
    }
    const int runs = option("--runs", "1").toInt();
    const int limit = option("--limit", "0").toInt();
    QString error;
    QList<Row> rows = readList(path, &error);
    if (!error.isEmpty()) {
        out(error);
        return 2;
    }
    if (limit > 0 && rows.size() > limit) {
        // An even spread over the list, so every category is in.
        QList<Row> picked;
        for (int i = 0; i < limit; ++i)
            picked << rows.at(i * rows.size() / limit);
        rows = picked;
    }

    const QString key = AiKey::load();
    if (key.isEmpty()) {
        out(QStringLiteral("no OpenRouter key in the keyring (secret-tool store --label='Calc OpenRouter key' app calc key openrouter)"));
        return 2;
    }

    QFile log;
    const QString outPath = option("--out");
    if (!outPath.isEmpty()) {
        log.setFileName(outPath);
        if (!log.open(QIODevice::Append | QIODevice::Text)) {
            out(QStringLiteral("cannot write %1").arg(outPath));
            return 2;
        }
    }

    QTemporaryDir dir;
    RateTable rates(prepareRates(dir), QUrl::fromLocalFile(dir.filePath("none")),
                    QUrl::fromLocalFile(dir.filePath("none")), QStringLiteral("/usr/share/qalculate"),
                    RateTable::StartLater);
    LineCalculator calc(dir.path());

    AiClient client;
    client.setKey(key);
    Ai::Options options = client.options();
    options.model = model;
    const QString reasoning = option("--reasoning", "default");
    options.reasoning = reasoning == "low" ? Ai::Options::Low : reasoning == "off" ? Ai::Options::Off : Ai::Options::Default;
    options.temperature = !args.contains("--no-temperature");
    const QString form = option("--form", "expression");
    if (form != QLatin1String("expression") && form != QLatin1String("convert")) {
        out(QStringLiteral("--form is expression or convert"));
        return 2;
    }
    options.form = form == QLatin1String("convert") ? Ai::Options::Convert : Ai::Options::Expression;
    client.setOptions(options);
    client.setTimeout(option("--timeout", "20000").toInt());

    int done = 0;
    for (int run = 1; run <= runs; ++run) {
        for (const Row &r : std::as_const(rows)) {
            const Ai::Masked m = Ai::mask(r.sentence);
            AiClient::Answer answer;
            QEventLoop loop;
            QObject::connect(&client, &AiClient::answered, &loop,
                             [&](const QString &, const AiClient::Answer &a) {
                                 answer = a;
                                 loop.quit();
                             });
            client.ask(m.text);
            loop.exec();
            QObject::disconnect(&client, &AiClient::answered, &loop, nullptr);

            QString verdict, line, why, got;
            judge(calc, r.expected, m, answer.status, answer.expression, answer.detail, &verdict, &line, &why, &got);
            QJsonObject record{
                {"model", model},       {"run", run},
                {"category", r.category}, {"lang", r.lang},
                {"sentence", r.sentence}, {"masked", m.text},
                {"expected", r.expected}, {"answer", answer.expression},
                {"line", line},         {"result", got},
                {"verdict", verdict},   {"why", why},
                {"provider", answer.provider}, {"ms", answer.milliseconds},
                {"cost", answer.cost},
            };
            if (options.form == Ai::Options::Convert) {
                record["format"] = "convert";
                record["form"] = answer.form;
            }
            const QByteArray json = QJsonDocument(record).toJson(QJsonDocument::Compact);
            if (log.isOpen()) {
                log.write(json + '\n');
                log.flush();
            }
            ++done;
            out(QStringLiteral("%1/%2 %3 %4 ms  %5")
                    .arg(done).arg(rows.size() * runs).arg(verdict, -15).arg(answer.milliseconds, 5).arg(r.sentence));
        }
    }
    return 0;
}

} // namespace

QString aiBenchVerdict(const QString &dir, const QString &sentence, const QString &expected, const QString &answer,
                       QString *why) {
    LineCalculator calc(dir);
    QString verdict, line, reason, got;
    judge(calc, expected, Ai::mask(sentence), AiClient::Ok, answer, {}, &verdict, &line, &reason, &got);
    if (why)
        *why = reason;
    return verdict;
}

int runAiCommand(int argc, char *argv[]) {
    bool wanted = false;
    for (int i = 1; i < argc; ++i)
        wanted = wanted || QByteArray(argv[i]) == "--ai-verify-list" || QByteArray(argv[i]) == "--ai-bench"
                 || QByteArray(argv[i]) == "--ai-rejudge";
    if (!wanted)
        return -1;
    QCoreApplication app(argc, argv);
    app.setApplicationName("calc");
    const QStringList args = app.arguments();
    if (args.contains("--ai-verify-list"))
        return verifyList(args.value(args.indexOf("--ai-verify-list") + 1));
    if (args.contains("--ai-rejudge"))
        return rejudge(args);
    return bench(args);
}
