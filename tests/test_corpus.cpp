#include <QtTest>

#include <QElapsedTimer>
#include <QFile>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>

#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// The corpus: everyday notepad lines, the guard against a new rule that
// meets a neighbour of its tested examples and changes a result there.
//
// tests/corpus/everyday.tsv holds one row per line: the notepad line, a
// tab, the state, a tab, the result (empty for errors and notes). Each
// line is calculated as a notepad of its own, as FreeTextTests rows are,
// with no names from other rows and no exchange rates, and must come out
// exactly as the file says.
//
// The lines are everyday notepad lines written by reviewers. Left out are
// lines with a currency other than the euro (rates differ between
// machines), lines with a tab, and lines that take longer than 100 ms or
// are "Too complex" (both depend on the machine's speed).
//
// A changed row is a decision, not an accident: when a change of calc
// changes a row, the new result must be what the change was made for.
// Regenerate the file only then, and read the diff of it row by row:
//
//   CALC_ONLY=CorpusTests CALC_CORPUS_WRITE=1 ./calc_tests regenerate
//       writes the file again from its own lines, with today's results;
//   CALC_CORPUS_WRITE=<file of lines>
//       adds the lines of that file (one per line), left out as above.
class CorpusTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    static QString corpusPath() { return QStringLiteral(CALC_SOURCE_DIR "/tests/corpus/everyday.tsv"); }

    struct Row {
        QString line, state, result;
    };

    // *ok is false when the file cannot be read.
    static QList<Row> readCorpus(bool *ok = nullptr) {
        QList<Row> rows;
        QFile file(corpusPath());
        if (ok)
            *ok = true;
        if (!file.open(QIODevice::ReadOnly)) {
            if (ok)
                *ok = false;
            return rows;
        }
        for (const QByteArray &raw : file.readAll().split('\n')) {
            if (raw.isEmpty())
                continue;
            const QStringList fields = QString::fromUtf8(raw).split(QLatin1Char('\t'));
            rows << Row{fields.value(0), fields.value(1), fields.value(2)};
        }
        return rows;
    }

    // What the notepad shows for the line alone.
    Row calculate(const QString &line) {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText(line);
        QVariantMap map = pad.lines().constFirst().toMap();
        // Out of time on a busy machine: once more, as calc does by itself
        // a moment later (Notepad::retryOutOfTime). A notepad of its own, or
        // the first result might be kept.
        if (map.value("outOfTime").toBool()) {
            Notepad again(m_dir.filePath("none.json"));
            again.setText(line);
            map = again.lines().constFirst().toMap();
        }
        const QString state = map.value("state").toString();
        return Row{line, state, state == QLatin1String("error") ? QString() : map.value("result").toString()};
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // No exchange rates, whatever ran before (as in FreeTextTests).
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    void everydayLinesKeepTheirResults() {
        const QList<Row> rows = readCorpus();
        QVERIFY2(rows.size() >= 2000, qPrintable(QString("%1 rows in %2").arg(rows.size()).arg(corpusPath())));
        QStringList changed;
        for (const Row &row : rows) {
            const Row now = calculate(row.line);
            if (now.state != row.state || now.result != row.result)
                changed << QString("%1  |  file: %2 %3  |  now: %4 %5")
                               .arg(row.line, row.state, row.result, now.state, now.result);
        }
        QVERIFY2(changed.isEmpty(), qPrintable(QString("%1 of %2 rows changed:\n").arg(changed.size()).arg(rows.size())
                                               + changed.join('\n')));
    }

    // Writes the file again (see the top of this file); skipped otherwise.
    void regenerate() {
        const QString source = qEnvironmentVariable("CALC_CORPUS_WRITE");
        if (source.isEmpty())
            QSKIP("CALC_CORPUS_WRITE is not set");
        // A file that is there but cannot be read must not be written
        // over with what is left.
        bool readable = false;
        const QList<Row> kept = readCorpus(&readable);
        QVERIFY2(readable || !QFileInfo::exists(corpusPath()), "tests/corpus/everyday.tsv cannot be read");
        QStringList lines;
        for (const Row &row : kept)
            lines << row.line;
        // The lines already in the file stay, whatever this machine's
        // speed today; only new lines are sifted.
        const qsizetype existing = lines.size();
        if (source != QLatin1String("1")) {
            QFile file(source);
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(source));
            for (const QByteArray &raw : file.readAll().split('\n'))
                lines << QString::fromUtf8(raw);
        }
        // Any currency other than the euro: a symbol, a code, a word.
        static const QRegularExpression foreign(
            QStringLiteral("(?!€)\\p{Sc}|(?-i:(?<![\\p{L}])(?:(?!EUR)[A-Z]{3}|DM)(?![\\p{L}]))|(?<![\\p{L}])(?:"
                           "dollar|pfund|pound|sterling|franc|franken|yen|yuan|renminbi|bitcoin|rubel|ruble|zloty|złoty|"
                           "forint|rupie|rupee|kron|lira|peso|real\\b|rand\\b|won\\b|baht|dinar|dirham|schekel|shekel|"
                           "(?:usd|chf|gbp|jpy|cny|btc|pln|huf|inr|nok|dkk|czk|aud|cad|nzd|sgd|hkd|krw|zar|mxn|brl|ils|"
                           "thb|idr|ron|isk|myr|aed|afn|uah)(?![\\p{L}]))"),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        QList<Row> rows;
        QSet<QString> seen;
        int foreignLines = 0, slow = 0;
        for (qsizetype at = 0; at < lines.size(); ++at) {
            const QString &line = lines.at(at);
            if (line.trimmed().isEmpty() || line.contains(QLatin1Char('\t')) || seen.contains(line))
                continue;
            seen.insert(line);
            if (at < existing) {
                rows << calculate(line);
                continue;
            }
            if (line.contains(foreign)) {
                ++foreignLines;
                continue;
            }
            QElapsedTimer timer;
            timer.start();
            Notepad pad(m_dir.filePath("none.json"));
            pad.setText(line);
            const QVariantMap map = pad.lines().constFirst().toMap();
            if (timer.elapsed() > 100 || map.value("message").toString().startsWith(QLatin1String("Too complex"))
                || map.value("message").toString().contains(QLatin1String("exchange rate"))) {
                ++slow;
                continue;
            }
            rows << calculate(line);
        }
        // The old file is replaced only when every row is written.
        QSaveFile file(corpusPath());
        file.setDirectWriteFallback(false);
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (const Row &row : std::as_const(rows)) {
            const QByteArray out =
                (row.line + QLatin1Char('\t') + row.state + QLatin1Char('\t') + row.result + QLatin1Char('\n')).toUtf8();
            QCOMPARE(file.write(out), qint64(out.size()));
        }
        QVERIFY2(file.commit(), "tests/corpus/everyday.tsv could not be written");
        qInfo("%lld rows written; left out: %d with another currency, %d slow, too complex or without a rate",
              qint64(rows.size()), foreignLines, slow);
    }
};

CALC_TEST(CorpusTests)
#include "test_corpus.moc"
