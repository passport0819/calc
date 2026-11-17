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
    QStringList numbers;  // {"19", "240"}, as typed
};

// Replaces the numbers FreeText reads in line by N1, N2, ...
Masked mask(const QString &line);

// True when the masked line and the names hold no digit of the user any
// more: none glued to a word ("A4711", "Q3"), none in another script
// ("１２３"), no typed "N1" that would pass for a placeholder. A line that
// is not clean is never sent.
bool clean(const Masked &masked, const QStringList &names = {});

// Puts the numbers back into a model's expression. Fails (empty result,
// *error set) when a placeholder is missing or one is used that was never
// sent: the model has lost or invented a number.
QString unmask(const QString &expression, const QStringList &numbers, QString *error = nullptr);

// The instructions for the model: the line syntax calc reads, the JSON form
// of the answer and examples.
QString systemPrompt();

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
    double cost = -1;         // US dollars, -1 when not reported
};

// Reads OpenRouter's answer (an OpenAI-style chat completion whose message
// content is the agreed JSON).
Parsed parseReply(const QByteArray &body);

// The providers calc allows (the owner, 15.11.2026: none with seat or servers in
// China; unclear locations are not allowed). tools/ai-bench/providers.json
// gives the sources.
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
        double cost = -1;
        qint64 milliseconds = 0;
    };

    // endpoint: OpenRouter's chat completions unless a test gives its own.
    explicit AiClient(const QUrl &endpoint = {}, QObject *parent = nullptr);

    void setKey(const QString &key) { m_key = key; }
    bool hasKey() const { return !m_key.isEmpty(); }
    void setOptions(const Ai::Options &options) { m_options = options; }
    const Ai::Options &options() const { return m_options; }
    void setTimeout(int milliseconds) { m_timeoutMs = milliseconds; }
    QUrl endpoint() const { return m_endpoint; }

    // The request goes out at once; answered() follows, also on failure.
    void ask(const QString &maskedLine, const QStringList &names = {});
    void cancel();
    bool busy() const { return m_reply; }

    static QString describe(Status status);

signals:
    void answered(const QString &maskedLine, const AiClient::Answer &answer);

private:
    void send();
    void finish(QNetworkReply *reply);

    QUrl m_endpoint;
    QString m_key;
    Ai::Options m_options;
    int m_timeoutMs = 8000;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QString m_asked;
    QElapsedTimer m_clock;
    QTimer m_timer;
    bool m_timedOut = false;
    bool m_retried = false;
    QNetworkRequest m_request;
    QByteArray m_body;
    // Counts ask() and cancel(): a retry scheduled for one request never
    // sends another.
    quint64 m_generation = 0;
};
