#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <QNetworkReply>

#include <functional>
#include <utility>

class QNetworkAccessManager;

// The AI fallback of the Standard notepad. When calc does not understand a
// line ("19 Prozent Mehrwertsteuer auf 240 Euro"), a small language model at
// OpenRouter rewrites it into a line calc understands ("N2 EUR * N1%"), and
// calc calculates that line itself. The model never calculates.
//
// Before anything leaves the computer, every number of the line is replaced
// by a placeholder N1, N2, ... (Ai::mask); only the wording goes out. The
// answer must use every placeholder and no other (Ai::unmask), must be valid
// JSON of the agreed form (Ai::parseReply), and must then be understood by
// calc's own FreeText and libqalculate like anything typed; otherwise the
// line stays "not understood".
namespace Ai {

struct Masked {
    QString text;         // "N1 Prozent Mehrwertsteuer auf N2 Euro"
    QStringList numbers;  // {"19", "240"}, as typed; "30" for "dreißig", "12500" for "12 500"
    // A number word mask() could not read as a number ("zehn zwanzig",
    // "zwei Komma fünf", "5 hundert"): it stayed in text; or digits that may
    // be one number with its thousands apart, but are not read as one
    // ("10 000,500"). The line must not be sent (clean() is false).
    bool unread = false;
};

// Replaces the numbers FreeText reads in line by N1, N2, ..., and those
// written as words ("zwei mal dreißig", "twenty-three percent"), German or
// English; numbers then holds the numeral ("30"), which is what calc reads.
// Only clear number words: not the article ("ein"), not a word that may be
// another ("die Elf", "Mehl sieben", "one of the 5"), that stands in a
// longer one ("drei-Zimmer-Wohnung", "zweite"), a clock time ("halb drei")
// or a vague amount ("ein paar hundert"); those stay wording. In capitals
// they are numbers too, and with a capital inside a sentence above twelve or
// right before a unit, currency or percent ("Vier Stunden"). A count ends
// its number ("dreimal fünf" is N1mal N2). Number words that cannot be read
// as numbers here ("5 hundert", "zwei Komma fünf", "zehn zwanzig",
// "zwei,fünf") set unread: the line is not sent. names: the notepad names
// sent with the line, which stay as they are.
Masked mask(const QString &line, const QStringList &names = {});

// True when the masked line and the names hold no digit of the user any
// more: none glued to a word ("A4711", "Q3"), none in another script
// ("１２３", "𝟏𝟐𝟑"), no other number sign ("½", "⁶", "①", "🄂", "Ⅻ"; "²"
// and "³" right after a letter are unit exponents and stay, "m²", "cm³",
// but not after a number or a space: "10³", "²²³³"), no typed "N1" that
// would pass for a placeholder, and no number word mask() left unread.
// Units spelled with a digit ("m2", "km2", "CO2") are wording. A line that
// is not clean is never sent.
bool clean(const Masked &masked, const QStringList &names = {});

// Puts the numbers back into a model's expression. Fails (empty result,
// *error set) when a placeholder is missing or one is used that was never
// sent: the model has lost or invented a number; also for a comment or a
// name ("#", "//", "="), a percent divided by 100 twice (only "/ 100" with
// a mass, volume or length after it and no percent before the "/", "N2 EUR
// / 100 g", is a price per 100 units) and money divided by a year (the
// money in any spelling: "EUR", "eur", "Euro", "€", a plain number or a
// name; the year as calc reads it: "year", "Year", "Jahr", "pro Jahr";
// only an amount calc reads as a unit that is no currency, "N1 km / 1
// year", "N1 MWh / Jahr", a conversion to a unit that is no currency, "to
// kW", and a year a time multiplied outside the divisor takes back, "N1
// EUR * N2 month / year", pass).
QString unmask(const QString &expression, const QStringList &numbers, QString *error = nullptr);

// True when every number typed with a minus before it ("Kontostand -500",
// "−5 Grad", masked "-N1" with no operand before the minus, or one with
// space before the minus and none after: "N1 Euro -N2 Euro") stands in the
// model's expression, every time, as the number typed: "-N1" after the
// start, "(" or an operator, maybe in parentheses ("N2 - (-N1)", "N2 *
// -N1"). A minus that subtracts it ("N2 - N1"), "+-", "-(-N1)", abs()
// around it, the square root of an even power of it ("sqrt((-N1)^2)") or a
// negative factor ("* -1") in the answer fails. names are
// the earlier lines' names the line uses (an operand before a minus like
// a number), and so is an amount with its unit or currency; a minus
// between two operands with space on both sides or on neither subtracts
// ("N1 € - N2 %", "N1€-N2%"). A discount, a minus right before a percentage
// that ends the line or stands before a separator, after money or a number
// ("Jacke N1 € −N2%"), subtracts too; then the answer must take the
// percentage off ("N1 * (1 - N2%)", "N1 - N2%"), and nothing else passes:
// calc calculates the answer with trial numbers and the percentage must
// come off exactly the amount before it, whatever else is added ("N1 + (1
// - N2%)" does not). The square root of an even power is found in any
// spelling and nesting, and a power of one is calculated: an exponent that
// is no whole number ("^(2/4)") is a root too.
bool signsKept(const QString &maskedLine, const QString &expression, const QStringList &names, QString *error = nullptr);
// True when the model's expression uses every name sent with the line
// (sent) and no other name of the notepad (known), read as the notepad
// reads them: the longest first, a name only where it stands on its own
// ("Miete" inside "Miete Juni" is no use of "Miete"), and a spelling that
// is one of calc's words is calc's ("e" is Euler's number, not the name E).
bool namesKept(const QString &expression, const QStringList &sent, const QStringList &known, QString *error = nullptr);

// For an answer that uses a name defined as a percentage ("Rabatt = 15 %"):
// resolved is the answer with the percentage written where its name stood
// ("N1 EUR * (15 %) / 100"). True when that percentage is divided by 100
// again or taken as a percent again ("Rabatt / 100", "Rabatt%"). The model
// sees only the name, so it cannot know the name is a percentage already.
bool percentageNameDividedAgain(const QString &resolved);

// The instructions for the model: the line syntax calc reads, the JSON form
// of the answer and examples.
QString systemPrompt();

// Round 5 ("convert"): instead of a free expression the model fills a form,
// {"understood", "expression", "from", "to"}. The expression is plain
// arithmetic (placeholders, the allowed constants, names, functions, no
// unit); "from" is the unit of its result and "to" the unit asked for, each
// from convertUnits() (an enum in the JSON schema). calc puts the line
// together (assemble) and calculates it; the model never sees a result.
QString systemPromptConvert();

// The units the form offers, as calc reads them ("km/h", "EUR/kg", "°C").
QStringList convertUnits();

// Puts the form together into one line: "(N1 * N2) EUR to USD". Empty, with
// *error set, when the expression holds a word that is no placeholder, name,
// function or constant (a unit belongs in "from"), a unit is not from
// convertUnits(), or "to" has nothing to convert.
QString assemble(const QString &expression, const QString &from, const QString &to, const QStringList &names,
                 QString *error = nullptr);

// The user message: the masked line, and the names of earlier notepad lines
// it may use ("Miete").
QString userMessage(const QString &maskedLine, const QStringList &names);

struct Options {
    QString model;
    QStringList providers;   // OpenRouter provider slugs; nothing else may answer
    // How much the model may think before it answers: Default leaves it to
    // the model, Low keeps it short, Off asks for none.
    enum Reasoning { Default, Low, Off };
    Reasoning reasoning = Default;
    // Some models take no temperature (OpenRouter then finds no provider
    // that honours every parameter).
    bool temperature = true;
    // Expression: the model writes the line (rounds 1-4). Convert: the
    // model fills the form above (round 5).
    enum Form { Expression, Convert };
    Form form = Expression;
};

// The options a model was measured with (tools/ai-bench/bench.sh): how it
// thinks and whether it takes a temperature. Unknown models get defaults.
Options optionsFor(const QString &model);

// The model calc asks unless settings.json names another.
QString defaultModel();

// The body of one request to OpenRouter's chat completions.
QByteArray requestBody(const Options &options, const QString &maskedLine, const QStringList &names);

struct Parsed {
    bool ok = false;          // a well-formed answer arrived
    bool understood = false;  // the model found a calculation
    QString expression;       // with placeholders
    QString error;            // why ok is false
    QString provider;         // who answered ("DeepInfra")
    QString form;             // Convert only: the form as it arrived, for the record
    double cost = -1;         // US dollars, -1 when not reported
};

// Reads OpenRouter's answer (an OpenAI-style chat completion whose message
// content is the agreed JSON).
// With Form::Convert the form is put together with assemble(); names are
// the earlier lines the expression may use.
Parsed parseReply(const QByteArray &body, Options::Form form = Options::Expression, const QStringList &names = {});

// The providers calc allows (the owner, 15.11.2026: none with seat or servers in
// China; unclear locations are not allowed, 29.11.2026: except Mistral as an
// EU company). tools/ai-bench/providers.json gives the sources.
QStringList allowedProviders();

} // namespace Ai

// Sends one masked line to OpenRouter and reports the answer. One request
// at a time; a new ask() cancels the one running.
class AiClient : public QObject {
    Q_OBJECT

public:
    enum Status { Ok, NotUnderstood, NoKey, Offline, Limit, BadKey, Timeout, Failed };
    Q_ENUM(Status)

    struct Answer {
        Status status = Failed;
        QString expression;  // with placeholders, Ok only
        QString detail;      // a short reason for the screen ("offline")
        QString provider;
        QString form;        // Convert only: the form as it arrived
        double cost = -1;
        qint64 milliseconds = 0;
    };

    // endpoint: OpenRouter's chat completions unless a test gives its own.
    explicit AiClient(const QUrl &endpoint = {}, QObject *parent = nullptr);

    // A new key also takes over a request under way (audit R03): it is
    // asked again with the new key, or answered NoKey when the key was
    // removed; the old key is never sent again. False when it is the key
    // the client has already.
    bool setKey(const QString &key);
    bool hasKey() const { return !m_key.isEmpty(); }
    void setOptions(const Ai::Options &options) { m_options = options; }
    const Ai::Options &options() const { return m_options; }
    void setTimeout(int milliseconds) { m_timeoutMs = milliseconds; }
    QUrl endpoint() const { return m_endpoint; }

    // The request goes out at once; answered() follows, also on failure.
    // What cannot go out at once (the certificates are read first, a second
    // try after "too many requests", a new key) is sent only while wanted()
    // still says so; if not, dropped() follows instead.
    void setWanted(std::function<bool()> wanted) { m_wanted = std::move(wanted); }
    void ask(const QString &maskedLine, const QStringList &names = {});
    void cancel();
    bool busy() const { return m_reply; }

    static QString describe(Status status);

signals:
    void answered(const QString &maskedLine, const AiClient::Answer &answer);
    void dropped();

private:
    void send();
    void finish(QNetworkReply *reply);

    QUrl m_endpoint;
    QString m_key;
    std::function<bool()> m_wanted;
    Ai::Options m_options;
    int m_timeoutMs = 8000;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QString m_asked;
    QStringList m_names;
    QElapsedTimer m_clock;
    QTimer m_timer;
    bool m_timedOut = false;
    bool m_retried = false;
    bool m_tooLarge = false;
    static constexpr qint64 MaxAnswerBytes = 1024 * 1024;
    QNetworkRequest m_request;
    QByteArray m_body;
    // Counts ask() and cancel(): a retry scheduled for one request never
    // sends another.
    quint64 m_generation = 0;
    // An answer of ask() (no key, no providers) waits in the event queue.
    bool m_queued = false;
};
