#include <QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>

#include "aihelper.h"
#include "notepad.h"
#include "testregistry.h"

namespace {

// A stand-in for OpenRouter on localhost: answers every request with the
// given status and body, after an optional delay, and keeps the last request.
class FakeServer : public QObject {
public:
    explicit FakeServer(int status = 200, QByteArray body = {}, int delayMs = 0)
        : m_status(status), m_body(std::move(body)), m_delay(delayMs) {
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = m_server.nextPendingConnection();
            QObject::connect(s, &QTcpSocket::readyRead, this, [this, s] {
                m_request += s->readAll();
                const int headerEnd = m_request.indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const QRegularExpression lengthRe("content-length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
                const auto m = lengthRe.match(QString::fromLatin1(m_request.left(headerEnd)));
                const int length = m.hasMatch() ? m.captured(1).toInt() : 0;
                if (m_request.size() < headerEnd + 4 + length)
                    return;
                ++requests;
                QTimer::singleShot(m_delay, s, [this, s] {
                    QByteArray reply = "HTTP/1.1 " + QByteArray::number(m_status) + " X\r\nContent-Type: application/json\r\n"
                                       "Content-Length: " + QByteArray::number(m_body.size()) + "\r\nConnection: close\r\n\r\n" + m_body;
                    s->write(reply);
                    s->disconnectFromHost();
                });
            });
        });
    }
    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/api/v1/chat/completions").arg(m_server.serverPort())); }
    QByteArray headers() const { return m_request.left(m_request.indexOf("\r\n\r\n")); }
    QJsonObject body() const { return QJsonDocument::fromJson(m_request.mid(m_request.indexOf("\r\n\r\n") + 4)).object(); }
    int requests = 0;

private:
    QTcpServer m_server;
    int m_status;
    QByteArray m_body;
    int m_delay;
    QByteArray m_request;
};

QByteArray completion(const QString &content, const QString &provider = "DeepInfra", double cost = 0.00002) {
    const QJsonObject o{{"provider", provider},
                        {"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"role", "assistant"}, {"content", content}}}}}},
                        {"usage", QJsonObject{{"cost", cost}}}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

AiClient::Answer askOnce(AiClient &client, const QString &line) {
    AiClient::Answer answer;
    bool done = false;
    QObject::connect(&client, &AiClient::answered, &client, [&](const QString &, const AiClient::Answer &a) {
        answer = a;
        done = true;
    });
    client.ask(line);
    QElapsedTimer clock;
    clock.start();
    while (!done && clock.elapsed() < 15000)
        QTest::qWait(10);
    if (!done)
        answer.detail = QStringLiteral("no answer within 15 s");
    return answer;
}

} // namespace

class AiTests : public QObject {
    Q_OBJECT

private slots:
    void maskReplacesEveryNumber_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("masked");
        QTest::addColumn<QStringList>("numbers");
        QTest::newRow("vat") << "19 Prozent Mehrwertsteuer auf 240 Euro" << "N1 Prozent Mehrwertsteuer auf N2 Euro"
                             << QStringList{"19", "240"};
        QTest::newRow("comma") << "Rechnung 47,50 €, 10% Trinkgeld" << "Rechnung N1 €, N2% Trinkgeld"
                               << QStringList{"47,50", "10"};
        QTest::newRow("glued unit") << "5kg Äpfel für 6.75 EUR" << "N1kg Äpfel für N2 EUR" << QStringList{"5", "6.75"};
        QTest::newRow("thousands") << "1.200 Euro über 8 Jahre" << "N1 Euro über N2 Jahre" << QStringList{"1.200", "8"};
        QTest::newRow("exponent") << "2e5 Bytes in MB" << "N1 Bytes in MB" << QStringList{"2e5"};
        QTest::newRow("no number") << "Einkaufsliste" << "Einkaufsliste" << QStringList{};
    }

    void maskReplacesEveryNumber() {
        QFETCH(QString, line);
        QFETCH(QString, masked);
        QFETCH(QStringList, numbers);
        const Ai::Masked m = Ai::mask(line);
        QCOMPARE(m.text, masked);
        QCOMPARE(m.numbers, numbers);
    }

    // Over the whole test list: no digit of a sentence goes out, except the
    // placeholder numbers themselves.
    void noTypedDigitLeavesInTheTestList() {
        QFile file(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/sentences.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        int lines = 0;
        const QRegularExpression placeholder("(?<![\\p{L}\\p{Nd}_])N\\d+", QRegularExpression::UseUnicodePropertiesOption);
        for (const QByteArray &raw : file.readAll().split('\n')) {
            const QString row = QString::fromUtf8(raw);
            if (row.isEmpty() || row.startsWith('#'))
                continue;
            const QString sentence = row.split('\t').value(2);
            QString sent = Ai::mask(sentence).text;
            sent.remove(placeholder);
            QVERIFY2(!sent.contains(QRegularExpression("\\d")), qPrintable(sentence + " -> " + sent));
            const QByteArray body = Ai::requestBody(Ai::Options{"m", Ai::allowedProviders(), Ai::Options::Default}, Ai::mask(sentence).text, {});
            const QString user = QJsonDocument::fromJson(body).object()["messages"].toArray()[1].toObject()["content"].toString();
            QCOMPARE(user, Ai::mask(sentence).text);
            ++lines;
        }
        QVERIFY(lines >= 170);
    }

    void unmaskPutsNumbersBack() {
        QString error;
        QCOMPARE(Ai::unmask("N2 EUR * N1%", {"19", "240"}, &error), QString("240 EUR * 19%"));
        QVERIFY(error.isEmpty());
        QCOMPARE(Ai::unmask("(N1 + N2 + N3) / 3", {"7,5", "8", "9,25"}), QString("(7,5 + 8 + 9,25) / 3"));
        QCOMPARE(Ai::unmask("N1kg to lb", {"5"}), QString("5kg to lb"));
        QCOMPARE(Ai::unmask("Miete * 6", {}), QString("Miete * 6"));
    }

    void unmaskRefusesLostOrInventedNumbers() {
        QString error;
        QVERIFY(Ai::unmask("N1 * 19%", {"19", "240"}, &error).isEmpty()); // N2 lost
        QVERIFY(error.contains("N2"));
        QVERIFY(Ai::unmask("N1 * N3", {"19", "240"}, &error).isEmpty()); // N3 never sent
        QVERIFY(error.contains("N3"));
        QVERIFY(Ai::unmask("N0 + N1 + N2", {"1", "2"}, &error).isEmpty());
        // A percent divided by 100 twice gives a plausible wrong number.
        for (const QString &twice : {QString("N2 EUR * N1% / 100"), QString("(N2 * N1%)/100"), QString("N2 * N1 % * 0.01")}) {
            QVERIFY2(Ai::unmask(twice, {"7", "12,50"}, &error).isEmpty(), qPrintable(twice));
            QVERIFY(error.contains("twice"));
        }
        QCOMPARE(Ai::unmask("N2 * N1% / 1000", {"7", "5"}), QString("5 * 7% / 1000"));
        QCOMPARE(Ai::unmask("(N2 - N1) / N1 * 100", {"7", "8"}), QString("(8 - 7) / 7 * 100"));
    }

    void parseReplyAcceptsOnlyTheAgreedForm() {
        Ai::Parsed p = Ai::parseReply(completion(R"({"understood": true, "expression": "N2 EUR * N1%"})"));
        QVERIFY(p.ok);
        QVERIFY(p.understood);
        QCOMPARE(p.expression, QString("N2 EUR * N1%"));
        QCOMPARE(p.provider, QString("DeepInfra"));
        QCOMPARE(p.cost, 0.00002);

        p = Ai::parseReply(completion("```json\n{\"understood\": true, \"expression\": \"N1 h to min\"}\n```"));
        QVERIFY(p.ok);
        QCOMPARE(p.expression, QString("N1 h to min"));

        p = Ai::parseReply(completion(R"({"understood": false, "expression": ""})"));
        QVERIFY(p.ok);
        QVERIFY(!p.understood);

        p = Ai::parseReply(completion(R"({"understood": true, "expression": ""})"));
        QVERIFY(!p.understood); // nothing to calculate

        for (const QString &bad : {QString("The answer is 45.6"), QString(R"({"expression": "N1"})"),
                                   QString(R"({"understood": "yes", "expression": "N1"})"), QString("{")}) {
            p = Ai::parseReply(completion(bad));
            QVERIFY2(!p.ok, qPrintable(bad));
            QVERIFY(!p.understood);
        }
        p = Ai::parseReply(completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(QString(250, 'N'))));
        QVERIFY(!p.ok);
        QVERIFY(!Ai::parseReply("<html>").ok);
        QVERIFY(!Ai::parseReply(R"({"error": {"message": "no"}})").ok);
    }

    void requestNamesOnlyAllowedProvidersWithoutFallback() {
        const QJsonObject body =
            QJsonDocument::fromJson(Ai::requestBody(Ai::Options{"google/gemma-4-26b-a4b-it", Ai::allowedProviders(), Ai::Options::Default},
                                                    "N1 Prozent von N2", {"Miete"}))
                .object();
        const QJsonObject provider = body["provider"].toObject();
        QCOMPARE(provider["allow_fallbacks"].toBool(true), false);
        QCOMPARE(provider["require_parameters"].toBool(), true);
        QStringList only;
        for (const QJsonValue &v : provider["only"].toArray())
            only << v.toString();
        QCOMPARE(only, Ai::allowedProviders());
        for (const QString &banned : {"siliconflow", "novita", "alibaba", "deepseek", "moonshotai", "z-ai", "minimax",
                                      "baidu", "tencent", "parasail", "primeintellect", "venice"})
            QVERIFY2(!only.contains(banned), qPrintable(banned));
        QCOMPARE(body["model"].toString(), QString("google/gemma-4-26b-a4b-it"));
        QCOMPARE(body["temperature"].toInt(-1), 0);
        QVERIFY(!body.contains("reasoning"));
        QCOMPARE(body["response_format"].toObject()["type"].toString(), QString("json_schema"));
        const QString user = body["messages"].toArray()[1].toObject()["content"].toString();
        QCOMPARE(user, QString("N1 Prozent von N2\n(names: Miete)"));
    }

    void clientSendsWithoutCookiesAndReadsTheAnswer() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 EUR * N1%"})"));
        AiClient client(server.url());
        client.setKey("test-key");
        Ai::Options o = client.options();
        o.model = "test/model";
        client.setOptions(o);
        const AiClient::Answer a = askOnce(client, "N1 Prozent auf N2 Euro");
        QCOMPARE(a.status, AiClient::Ok);
        QCOMPARE(a.expression, QString("N2 EUR * N1%"));
        QCOMPARE(a.provider, QString("DeepInfra"));
        const QString headers = QString::fromLatin1(server.headers()).toLower();
        QVERIFY(headers.contains("user-agent: calc\r\n"));
        QVERIFY(headers.contains("authorization: bearer test-key"));
        QVERIFY(!headers.contains("cookie"));
        QCOMPARE(server.body()["provider"].toObject()["allow_fallbacks"].toBool(true), false);
        QCOMPARE(server.body()["model"].toString(), QString("test/model"));
    }

    void clientReportsEveryFailure() {
        {
            AiClient client(QUrl("http://127.0.0.1:9/none"));
            const AiClient::Answer a = askOnce(client, "N1 x");
            QCOMPARE(a.status, AiClient::NoKey); // no key: nothing goes out
        }
        {
            FakeServer server(402, R"({"error": {"message": "limit"}})");
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Limit);
        }
        {
            FakeServer server(401, "{}");
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::BadKey);
        }
        {
            FakeServer server(200, completion(R"({"understood": true, "expression": "N1"})"), 3000);
            AiClient client(server.url());
            client.setKey("k");
            client.setTimeout(300);
            QCOMPARE(askOnce(client, "N1").status, AiClient::Timeout);
        }
        {
            QTcpServer closed;
            closed.listen(QHostAddress::LocalHost);
            const quint16 port = closed.serverPort();
            closed.close(); // nobody listens there now
            AiClient client(QUrl(QStringLiteral("http://127.0.0.1:%1/x").arg(port)));
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Offline);
        }
        {
            FakeServer server(200, completion("45.6"));
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Failed);
        }
        {
            FakeServer server(200, completion(R"({"understood": false, "expression": ""})"));
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "Einkaufsliste").status, AiClient::NotUnderstood);
        }
    }
};

CALC_TEST(AiTests)

// The AI fallback in the notepad, against a stand-in for OpenRouter.
class AiNotepadTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    struct Setup {
        FakeServer server;
        AiClient client;
        Notepad pad;
        Setup(const QString &dir, int status, const QByteArray &body, const QString &key = "k")
            : server(status, body), client(server.url()), pad(dir + "/settings.json") {
            pad.setKeyStore([key] { return key; }, [](const QString &) { return true; });
            pad.setAi(&client);
        }
        QVariantMap line(int i) const { return pad.lines().value(i).toMap(); }
        QString sent() const { return server.body()["messages"].toArray()[1].toObject()["content"].toString(); }
    };

    static QByteArray says(const QString &expression) {
        return completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(expression));
    }

private slots:
    void init() { QFile::remove(m_dir.filePath("ai-cache.json")); }

    void nothingGoesOutWhileTyping() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
        s.pad.setCursorLine(0);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        QCOMPARE(s.line(0)["state"].toString(), QString("error"));
        QVERIFY(s.line(0)["aiHint"].toBool());
    }

    void leavingTheLineAsksAndCalcCalculates() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("45.6"));
        QVERIFY(s.line(0)["ai"].toBool());
        QCOMPARE(s.line(0)["aiLine"].toString(), QString("240 * 19%"));
        QCOMPARE(s.server.requests, 1);
        // Only the wording went out, no digit of the line.
        QCOMPARE(s.sent(), QString("N1 Prozent Mehrwertsteuer auf N2"));
        QVERIFY(!s.server.body().toVariantMap().isEmpty());
        // The replacement puts calc's own line in place of the sentence.
        const QVariantMap r = s.pad.aiReplacement(0);
        QCOMPARE(r["start"].toInt(), 0);
        QCOMPARE(r["end"].toInt(), 33);
        QCOMPARE(r["text"].toString(), QString("240 * 19%"));
    }

    void theSameWordingIsAskedOnlyOnce() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n7 Prozent Mehrwertsteuer auf 300\n");
            s.pad.setCursorLine(2);
            QCOMPARE(s.line(1)["state"].toString(), QString("ok")); // from the cache at once
            QCOMPARE(s.line(1)["result"].toString(), QString("21"));
            QCOMPARE(s.server.requests, 1);
        }
        // After a restart the answer is still known.
        Setup again(m_dir.path(), 200, says("N1"));
        again.pad.setText("5 Prozent Mehrwertsteuer auf 100\n");
        again.pad.setCursorLine(1);
        QCOMPARE(again.line(0)["result"].toString(), QString("5"));
        QTest::qWait(200);
        QCOMPARE(again.server.requests, 0);
    }

    void namesGoOutButNotTheirValues() {
        Setup s(m_dir.path(), 200, says("Miete * 6"));
        s.pad.setText("Miete = 850\nMiete für ein halbes Jahr\n");
        s.pad.setCursorLine(2);
        QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(1)["result"].toString(), QString("5,100"));
        QCOMPARE(s.sent(), QString("Miete für ein halbes Jahr\n(names: Miete)"));
        QVERIFY(!QJsonDocument(s.server.body()).toJson().contains("850"));
    }

    void badAnswersNeverGiveANumber_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("message");
        QTest::newRow("lost number") << says("N1 * 19%") << "did not work";
        QTest::newRow("invented placeholder") << says("N1 * N3") << "did not work";
        QTest::newRow("unknown word") << says("N2 hallo N1") << "did not work";
        QTest::newRow("not json") << completion("45.6") << "AI error";
        QTest::newRow("no calculation") << completion(R"({"understood": false, "expression": ""})") << "no calculation";
    }

    void badAnswersNeverGiveANumber() {
        QFETCH(QByteArray, body);
        QFETCH(QString, message);
        Setup s(m_dir.path(), 200, body);
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
        QVERIFY(s.line(0)["result"].toString().isEmpty());
        QVERIFY2(s.line(0)["message"].toString().contains(message), qPrintable(s.line(0)["message"].toString()));
    }

    void failuresSayWhy() {
        {
            Setup s(m_dir.path(), 200, says("N1"), QString());
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QVERIFY(s.line(0)["message"].toString().contains("no OpenRouter key"));
            QTest::qWait(200);
            QCOMPARE(s.server.requests, 0);
        }
        {
            Setup s(m_dir.path(), 402, R"({"error": {"message": "limit"}})");
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_VERIFY(s.line(0)["message"].toString().contains("limit reached"));
            QCOMPARE(s.line(0)["state"].toString(), QString("error"));
        }
        {
            QTcpServer closed;
            closed.listen(QHostAddress::LocalHost);
            const quint16 port = closed.serverPort();
            closed.close();
            AiClient client(QUrl(QStringLiteral("http://127.0.0.1:%1/x").arg(port)));
            Notepad pad(m_dir.filePath("settings.json"));
            pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            pad.setAi(&client);
            pad.setText("19 Prozent Mehrwertsteuer auf 240\n5 + 3\n");
            pad.setCursorLine(1);
            QTRY_VERIFY(pad.lines().value(0).toMap()["message"].toString().contains("offline"));
            // The rest of the pad calculates as always.
            QCOMPARE(pad.lines().value(1).toMap()["result"].toString(), QString("8"));
        }
    }

    void switchedOffNothingGoesOut() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        s.pad.setAiEnabled(false);
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        QCOMPARE(s.line(0)["state"].toString(), QString("error"));
        s.pad.setAiEnabled(true); // settings.json is shared by the tests
    }
};

CALC_TEST(AiNotepadTests)
#include "test_ai.moc"
