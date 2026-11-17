#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>

#include "aihelper.h"
#include "notepad.h"
#include "ratetable.h"
#include "fakeserver.h"
#include "testregistry.h"

namespace {

// Exchange rates for currency lines: libqalculate's bundled table, nothing
// fetched, nothing of the user's.
struct BundledRates {
    QTemporaryDir dir;
    RateTable rates{dir.path(), QUrl::fromLocalFile(dir.filePath("none")), QUrl::fromLocalFile(dir.filePath("none")),
                    QStringLiteral("/usr/share/qalculate"), RateTable::StartLater};
};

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
            QVERIFY2(!sent.contains(QRegularExpression("\\d", QRegularExpression::UseUnicodePropertiesOption)),
                     qPrintable(sentence + " -> " + sent));
            QVERIFY2(Ai::clean(Ai::mask(sentence)), qPrintable(sentence));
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
        QVERIFY(Ai::unmask("N1 * 2", {"19", "240"}, &error).isEmpty()); // N2 lost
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
        // A number the model brings itself is a made-up fact unless it is a
        // constant the wording implies.
        QVERIFY(Ai::unmask("N1 * 3700000", {"2"}, &error).isEmpty());
        QVERIFY(error.contains("3700000"));
        QVERIFY(Ai::unmask("N1 * 1.852 to km/h", {"25"}, &error).isEmpty());
        QCOMPARE(Ai::unmask("N1 / 12", {"4,20"}), QString("4,20 / 12"));
        QCOMPARE(Ai::unmask("N1 h * 60 to min", {"3"}), QString("3 h * 60 to min"));
        QCOMPARE(Ai::unmask("N1 m^2 * N2 EUR/m^2", {"85", "11,80"}), QString("85 m^2 * 11,80 EUR/m^2"));
        // Money is not divided by a year.
        QVERIFY(Ai::unmask("N1 EUR * N2% / 1 year", {"12000", "3,5"}, &error).isEmpty());
        QVERIFY(error.contains("time unit"));
        QCOMPARE(Ai::unmask("N1 km / (N2 min) to km/h", {"10", "52"}), QString("10 km / (52 min) to km/h"));
        QCOMPARE(Ai::unmask("N1 EUR/month * N2 year", {"29,99", "2"}), QString("29,99 EUR/month * 2 year"));
        QCOMPARE(Ai::unmask("(N2 - N1) / N1 * 100", {"7", "8"}), QString("(8 - 7) / 7 * 100"));
    }

    // Digits mask() cannot replace never leave: such a line is not clean.
    void cleanRefusesHiddenDigits_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QStringList>("names");
        QTest::addColumn<bool>("clean");
        QTest::newRow("plain") << "19 Prozent Mehrwertsteuer auf 240 Euro" << QStringList{} << true;
        QTest::newRow("name") << "Miete für ein halbes Jahr" << QStringList{"Miete"} << true;
        QTest::newRow("password") << "PIN hunter2 plus 5" << QStringList{} << false;
        QTest::newRow("invoice") << "Rechnung A4711 über 50 Euro" << QStringList{} << false;
        QTest::newRow("quarter") << "Q3 Umsatz 1200 Euro" << QStringList{} << false;
        QTest::newRow("glued x") << "3x5 Meter" << QStringList{} << false;
        QTest::newRow("variable") << "x2 + 5" << QStringList{} << false;
        QTest::newRow("iban") << "IBAN DE89 3704 0044 plus 5" << QStringList{} << false;
        QTest::newRow("underscore") << "Rechnung_2024_17 + 5" << QStringList{} << false;
        QTest::newRow("fullwidth") << "１２３ Euro mal 2" << QStringList{} << false;
        QTest::newRow("arabic-indic") << "٣٠٠ Euro mal 2" << QStringList{} << false;
        QTest::newRow("typed placeholder") << "Konto N7 plus 5" << QStringList{} << false;
        QTest::newRow("name with digit") << "Konto2 für ein halbes Jahr" << QStringList{"Konto2"} << false;
    }

    void cleanRefusesHiddenDigits() {
        QFETCH(QString, line);
        QFETCH(QStringList, names);
        QFETCH(bool, clean);
        QCOMPARE(Ai::clean(Ai::mask(line), names), clean);
    }

    // The model's own numbers are read the way calc reads them, so an
    // exponent, a decimal comma or a digit glued to a placeholder is never
    // a whitelisted constant.
    void unmaskRefusesDisguisedNumbers() {
        for (const QString &bad : {QString("N1 * 9e9"), QString("N1 * 2e5"), QString("N1 * .37"), QString("N1 * 3,7"),
                                   QString("N1 * 12,5"), QString("N1 * 3 7"), QString("N1.5 * 2"), QString("N1,5 * 2"),
                                   QString("N1 5"), QString("N1 * x2"), QString("N1 * \uFF11\uFF12"),
                                   QString("N1 * 1e30")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"4"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(!error.isEmpty(), qPrintable(bad));
        }
        QCOMPARE(Ai::unmask("N1 * 0.5", {"4"}), QString("4 * 0.5"));
        QCOMPARE(Ai::unmask("log10(N1)", {"1000"}), QString("log10(1000)"));
        QCOMPARE(Ai::unmask("N1 m^2 * 2", {"4"}), QString("4 m^2 * 2"));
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

    // Round 5: the form is put together by calc, and only plain arithmetic
    // and units from the list get through.
    void assembleBuildsTheLine_data() {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<QStringList>("names");
        QTest::addColumn<QString>("line"); // empty: refused
        const QStringList none;
        QTest::newRow("plain") << "(N1 + N2) / 2" << "" << "" << none << "(N1 + N2) / 2";
        QTest::newRow("one token") << "N1" << "EUR" << "USD" << none << "N1 EUR to USD";
        QTest::newRow("parenthesised") << "N2 * N1%" << "EUR" << "" << none << "(N2 * N1%) EUR";
        QTest::newRow("speed") << "N1 / N2" << "km/min" << "km/h" << none << "(N1 / N2) km/min to km/h";
        QTest::newRow("same unit twice") << "N1 * N2" << "m^2" << "m^2" << none << "(N1 * N2) m^2";
        QTest::newRow("temperature") << "N1" << "°F" << "°C" << none << "N1 °F to °C";
        QTest::newRow("functions") << "sqrt(N1) + sin(N2 deg) * pi + e" << "" << "" << none
                                   << "sqrt(N1) + sin(N2 deg) * pi + e";
        QTest::newRow("name") << "Miete * 6" << "" << "USD" << QStringList{"Miete"} << "Miete * 6 to USD";
        QTest::newRow("name with space") << "Miete Juni / 2" << "" << "" << QStringList{"Miete Juni"} << "Miete Juni / 2";
        QTest::newRow("name alone") << "Miete" << "EUR" << "" << QStringList{"Miete"} << "Miete EUR";
        QTest::newRow("unit in expression") << "N1 kg * N2" << "EUR" << "" << none << "";
        QTest::newRow("currency in expression") << "N1 EUR" << "" << "USD" << none << "";
        QTest::newRow("euro sign in expression") << "N1 €" << "" << "" << none << "";
        QTest::newRow("unknown word") << "N1 * Einwohner" << "" << "" << none << "";
        QTest::newRow("name not on the pad") << "Miete * 6" << "" << "" << none << "";
        QTest::newRow("from not in list") << "N1" << "furlong" << "" << none << "";
        QTest::newRow("to not in list") << "N1" << "km" << "parsec" << none << "";
        QTest::newRow("to without from") << "N1" << "" << "USD" << none << "";
        QTest::newRow("empty") << " " << "EUR" << "" << none << "";
        QTest::newRow("too long") << QString(201, '1') << "" << "" << none << "";
        QTest::newRow("newline") << "N1\nN2" << "" << "" << none << "";
    }
    void assembleBuildsTheLine() {
        QFETCH(QString, expression);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(QStringList, names);
        QFETCH(QString, line);
        QString why;
        QCOMPARE(Ai::assemble(expression, from, to, names, &why), line);
        QCOMPARE(why.isEmpty(), !line.isEmpty());
    }

    // Every expected calculation of the test list can be written as the
    // form, and calc gives the same result for it (tests/ai/convert-forms.tsv).
    void everyExpectedCalculationFitsTheForm() {
        QHash<QString, int> wanted;
        {
            QFile list(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/sentences.tsv"));
            QVERIFY(list.open(QIODevice::ReadOnly | QIODevice::Text));
            for (const QString &l : QString::fromUtf8(list.readAll()).split('\n')) {
                const QStringList c = l.split('\t');
                if (!l.startsWith('#') && c.size() > 3 && !c.at(3).trimmed().isEmpty())
                    wanted.insert(c.at(3).trimmed(), 0);
            }
        }
        QVERIFY(wanted.size() > 100);
        QFile file(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/convert-forms.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        BundledRates rates;
        Notepad pad(rates.dir.filePath("settings.json"));
        const auto calc = [&pad](const QString &line) {
            pad.setText(line);
            return pad.lines().value(0).toMap();
        };
        int checked = 0;
        for (const QString &l : QString::fromUtf8(file.readAll()).split('\n')) {
            if (l.trimmed().isEmpty() || l.startsWith('#'))
                continue;
            const QStringList c = l.split('\t');
            QVERIFY2(c.size() >= 3, qPrintable(l));
            QString why;
            const QString line = Ai::assemble(c.at(1), c.at(2), c.value(3), {}, &why);
            QVERIFY2(!line.isEmpty(), qPrintable(c.at(0) + ": " + why));
            const QVariantMap got = calc(line), expected = calc(c.at(0));
            QCOMPARE(got.value("state").toString(), QString("ok"));
            QVERIFY2(got.value("result") == expected.value("result"),
                     qPrintable(QStringLiteral("%1 -> %2 gives %3, expected %4")
                                    .arg(c.at(0), line, got.value("result").toString(),
                                         expected.value("result").toString())));
            QVERIFY2(wanted.contains(c.at(0)), qPrintable(c.at(0) + " is not in sentences.tsv"));
            ++wanted[c.at(0)];
            ++checked;
        }
        for (auto it = wanted.cbegin(); it != wanted.cend(); ++it)
            QVERIFY2(it.value() == 1, qPrintable(it.key() + " has no form"));
        QCOMPARE(checked, int(wanted.size()));
    }

    // Every unit of the list is one calc reads.
    void everyFormUnitIsCalcs() {
        BundledRates rates;
        Notepad pad(rates.dir.filePath("settings.json"));
        const QStringList units = Ai::convertUnits();
        QCOMPARE(units.size(), int(QSet<QString>(units.cbegin(), units.cend()).size())); // no doubles
        for (const QString &u : units) {
            pad.setText(QStringLiteral("2 ") + u);
            QVERIFY2(pad.lines().value(0).toMap().value("state") == QStringLiteral("ok"), qPrintable(u));
        }
        QVERIFY(units.contains("EUR/kg"));
        QVERIFY(units.contains("km/h"));
        QVERIFY(!units.contains(QString()));
    }

    void convertRequestAsksForTheForm() {
        Ai::Options o = Ai::optionsFor(Ai::defaultModel());
        o.form = Ai::Options::Convert;
        const QJsonObject body = QJsonDocument::fromJson(Ai::requestBody(o, "N1 Euro in Dollar", {})).object();
        const QJsonObject format = body["response_format"].toObject()["json_schema"].toObject();
        QCOMPARE(format["name"].toString(), QString("calc_form"));
        QVERIFY(format["strict"].toBool());
        const QJsonObject schema = format["schema"].toObject();
        QCOMPARE(schema["required"].toArray(), (QJsonArray{"understood", "expression", "from", "to"}));
        QCOMPARE(schema["additionalProperties"].toBool(true), false);
        for (const char *field : {"from", "to"}) {
            QStringList allowed;
            for (const QJsonValue &v : schema["properties"].toObject()[field].toObject()["enum"].toArray())
                allowed << v.toString();
            QCOMPARE(allowed, QStringList{QString()} + Ai::convertUnits());
        }
        const QString system = body["messages"].toArray()[0].toObject()["content"].toString();
        QCOMPARE(system, Ai::systemPromptConvert());
        QVERIFY(system.contains("\"from\""));
        // Everything else as before: only the list, no fallback.
        QCOMPARE(body["provider"].toObject()["allow_fallbacks"].toBool(true), false);
        QCOMPARE(body["provider"].toObject()["only"].toArray().size(), Ai::allowedProviders().size());
        // The expression form is unchanged.
        o.form = Ai::Options::Expression;
        const QJsonObject plain = QJsonDocument::fromJson(Ai::requestBody(o, "N1 Euro in Dollar", {})).object();
        const QJsonObject plainSchema = plain["response_format"].toObject()["json_schema"].toObject()["schema"].toObject();
        QCOMPARE(plainSchema["required"].toArray(), (QJsonArray{"understood", "expression"}));
        QCOMPARE(plain["messages"].toArray()[0].toObject()["content"].toString(), Ai::systemPrompt());
    }

    void parseReplyPutsTheFormTogether() {
        const auto form = [](const QString &json, const QStringList &names = {}) {
            return Ai::parseReply(completion(json), Ai::Options::Convert, names);
        };
        Ai::Parsed p = form(R"({"understood": true, "expression": "N2 * N1%", "from": "EUR", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(p.understood);
        QCOMPARE(p.expression, QString("(N2 * N1%) EUR"));
        QVERIFY(p.form.contains("\"from\":\"EUR\""));
        p = form(R"({"understood": true, "expression": "Miete * 6", "from": "", "to": "USD"})", {"Miete"});
        QCOMPARE(p.expression, QString("Miete * 6 to USD"));
        p = form(R"({"understood": false, "expression": "", "from": "", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(!p.understood);
        QVERIFY(p.expression.isEmpty());
        // A form calc refuses gives no number, and says why.
        p = form(R"({"understood": true, "expression": "N1 kg * N2", "from": "EUR", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(!p.understood);
        QVERIFY(p.expression.isEmpty());
        QCOMPARE(p.error, QString("unit in the expression: kg"));
        p = form(R"({"understood": true, "expression": "N1", "from": "smoot", "to": ""})");
        QVERIFY(!p.understood);
        // Without both unit fields it is not the agreed form.
        p = form(R"({"understood": true, "expression": "N1", "from": "EUR"})");
        QVERIFY(!p.ok);
        // The expression form ignores the fields and never assembles.
        p = Ai::parseReply(completion(R"({"understood": true, "expression": "N1", "from": "EUR", "to": "USD"})"));
        QCOMPARE(p.expression, QString("N1"));
        QVERIFY(p.form.isEmpty());
    }

    void clientAssemblesTheForm() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1", "from": "EUR", "to": "USD"})"));
        AiClient client(server.url());
        client.setKey("test-key");
        Ai::Options o = client.options();
        o.form = Ai::Options::Convert;
        client.setOptions(o);
        const AiClient::Answer a = askOnce(client, "wie viel sind N1 Euro in Dollar");
        QCOMPARE(a.status, AiClient::Ok);
        QCOMPARE(a.expression, QString("N1 EUR to USD"));
        QVERIFY(a.form.contains("USD"));
        QCOMPARE(server.body()["response_format"].toObject()["json_schema"].toObject()["name"].toString(),
                 QString("calc_form"));

        FakeServer refused(200, completion(R"({"understood": true, "expression": "N1 EUR", "from": "", "to": "USD"})"));
        AiClient client2(refused.url());
        client2.setKey("test-key");
        client2.setOptions(o);
        const AiClient::Answer b = askOnce(client2, "wie viel sind N1 Euro in Dollar");
        QCOMPARE(b.status, AiClient::NotUnderstood);
        QCOMPARE(b.detail, QString("unit in the expression: EUR"));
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
        const QJsonObject provider = server.body()["provider"].toObject();
        QCOMPARE(provider["allow_fallbacks"].toBool(true), false);
        QCOMPARE(provider["require_parameters"].toBool(), true);
        QStringList only;
        for (const QJsonValue &v : provider["only"].toArray())
            only << v.toString();
        QCOMPARE(only, Ai::allowedProviders());
        QCOMPARE(server.body()["model"].toString(), QString("test/model"));
    }

    // The real client goes to OpenRouter, and every model gets the list.
    void clientGoesOnlyToOpenRouterWithTheList() {
        QCOMPARE(AiClient().endpoint(), QUrl("https://openrouter.ai/api/v1/chat/completions"));
        QCOMPARE(AiClient().options().providers, Ai::allowedProviders());
        QVERIFY(!Ai::allowedProviders().isEmpty());
        for (const QString &model : {Ai::defaultModel(), QString("anthropic/claude-haiku-5.5"), QString("unknown/model")})
            QCOMPARE(Ai::optionsFor(model).providers, Ai::allowedProviders());
        // Without the list nothing goes out.
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1"})"));
        AiClient client(server.url());
        client.setKey("k");
        Ai::Options o = client.options();
        o.providers.clear();
        client.setOptions(o);
        QCOMPARE(askOnce(client, "N1").status, AiClient::Failed);
        QCOMPARE(server.requests, 0);
    }

    // A cookie the server sets is never sent back, and a redirect to
    // another host is not followed.
    void clientKeepsNoCookiesAndFollowsNoRedirect() {
        {
            FakeServer server;
            server.setReplies({{429, "{}", 0, "Set-Cookie: session=abc; Path=/\r\n"},
                               {200, completion(R"({"understood": true, "expression": "N1"})"), 0, {}}});
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Ok);
            QCOMPARE(server.requests, 2);
            QVERIFY2(!QString::fromLatin1(server.headers(1)).toLower().contains("cookie"), server.headers(1).constData());
        }
        {
            FakeServer elsewhere(200, completion(R"({"understood": true, "expression": "N1"})"));
            FakeServer server;
            server.setReplies({{307, "{}", 0, "Location: " + elsewhere.url().toString().toLatin1() + "\r\n"}});
            AiClient client(server.url());
            client.setKey("k");
            QVERIFY(askOnce(client, "N1").status != AiClient::Ok);
            QTest::qWait(200);
            QCOMPARE(elsewhere.requests, 0);
        }
    }

    // A second try after "too many requests" belongs to its own request: a
    // new question in the meantime is sent once, not twice.
    void retryNeverSendsANewerRequestTwice() {
        FakeServer server;
        server.setReplies({{429, "{}", 0, {}},
                           {200, completion(R"({"understood": true, "expression": "N1"})"), 1500, {}}});
        AiClient client(server.url());
        client.setKey("k");
        client.ask("first N1");
        QTRY_COMPARE(server.requests, 1);
        QTest::qWait(100); // the 429 is in, the second try waits
        client.cancel();
        bool done = false;
        QObject::connect(&client, &AiClient::answered, &client, [&](const QString &, const AiClient::Answer &) { done = true; });
        client.ask("second N1");
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QTest::qWait(300);
        QCOMPARE(server.requests, 2);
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
            // Too many requests: tried once more, then reported as an error.
            FakeServer server(429, R"({"error": {"message": "busy"}})");
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = askOnce(client, "N1");
            QCOMPARE(a.status, AiClient::Failed);
            QCOMPARE(server.requests, 2);
        }
        {
            FakeServer server(429, "{}");
            AiClient client(server.url());
            client.setKey("k");
            client.setTimeout(1500); // no time for a second try
            QCOMPARE(askOnce(client, "N1").status, AiClient::Failed);
            QCOMPARE(server.requests, 1);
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
        // A cut-off answer is "partial" for calc: no number for it.
        QTest::newRow("dangling operator") << says("N2 EUR * N1% +") << "did not work";
        QTest::newRow("invented exponent") << says("N2 * N1% * 9e9") << "did not work";
        QTest::newRow("invented decimal comma") << says("N2 * N1% * 3,7") << "did not work";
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
        // The short form for the result column says the same.
        const QString note = s.line(0)["aiNote"].toString();
        const QString expected = message == "did not work" ? "AI reading failed"
                               : message == "no calculation" ? "AI: no calculation" : "AI error";
        QVERIFY2(note.startsWith(expected), qPrintable(note));
    }

    // Every AI outcome without a number has a short note for the result
    // column, so it is seen without the cursor in the line (G92).
    void everyOutcomeHasANote() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("asking the AI"));
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QVERIFY(s.line(0)["aiNote"].toString().isEmpty()); // the line shows aiLine instead
            QCOMPARE(s.line(0)["aiLine"].toString(), QString("240 * 19%"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1"), QString());
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("no AI key"));
        }
        {
            Setup s(m_dir.path(), 200, says("N1 * 2"));
            s.pad.setText("Rechnung A4711 über 50 Euro\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("not sent to the AI"));
        }
        {
            Setup s(m_dir.path(), 500, QByteArray("{}"));
            s.pad.setText("Trinkgeld 10 Prozent auf 47 Euro\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["aiNote"].toString().startsWith("AI error"), qPrintable(s.line(0)["aiNote"].toString()));
        }
        {
            // While typing there is no note: nothing has gone out.
            Setup s(m_dir.path(), 200, says("N1"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(0);
            QVERIFY(s.line(0)["aiNote"].toString().isEmpty());
        }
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

    // Enter at the start of a sentence moves it one line down, onto the
    // cursor: it is being typed and nothing goes out. setText and then
    // setCursorLine (the old order of the editor) and edit() alike.
    void theLineUnderTheCursorIsNeverSent() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(0);
            s.pad.setText("\n19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(1);
            QTest::qWait(300);
            QCOMPARE(s.server.requests, 0);
            QVERIFY(s.line(1)["aiHint"].toBool());
            // Leaving it asks.
            s.pad.setCursorLine(0);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
            QCOMPARE(s.server.requests, 1);
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.edit("19 Prozent Mehrwertsteuer auf 240", 33);
            s.pad.edit("\n19 Prozent Mehrwertsteuer auf 240", 1);
            QCOMPARE(s.pad.cursorLine(), 1);
            QVERIFY(s.line(1)["aiHint"].toBool());
            // Enter in the middle: the second half is on the cursor.
            s.pad.edit("\nMwSt 19 Prozent\nauf 240 Euro bitte", 17);
            QCOMPARE(s.pad.cursorLine(), 2);
            QTest::qWait(300);
            QCOMPARE(s.line(2)["state"].toString(), QString("error"));
            QVERIFY(s.line(2)["aiHint"].toBool());
            // Joining two lines (Backspace at a line start) with more below.
            s.pad.edit("\nMwSt 19 Prozent auf 240 Euro bitte\n5 + 3", 17);
            QCOMPARE(s.pad.cursorLine(), 1);
            QTest::qWait(300);
            QCOMPARE(s.server.requests, 1); // only "MwSt 19 Prozent", which was left
            QVERIFY(!s.sent().contains("bitte"));
            // Typing Enter at the end of a sentence finishes it.
            s.pad.edit("\nMwSt 19 Prozent auf 240 Euro bitte\n\n5 + 3", 36);
            QTRY_COMPARE(s.server.requests, 2);
            QCOMPARE(s.sent(), QString("MwSt N1 Prozent auf N2 Euro bitte"));
        }
    }

    // A queued question waits behind a slow one; when the cursor comes
    // back to its line in the meantime, it is not sent.
    void aQueuedLineTheCursorReturnsToIsNotSent() {
        FakeServer server;
        server.setReplies({{200, says("N2 * N1%"), 600, {}}});
        AiClient client(server.url());
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        pad.setAi(&client);
        const QString text = "19 Prozent Mehrwertsteuer auf 240\nTrinkgeld 10 Prozent auf 47 Euro\n";
        pad.edit(text, int(text.size())); // both left by Enter, asked in order
        QTRY_COMPARE(server.requests, 1);
        pad.setCursorLine(1); // back into the second sentence
        QTRY_COMPARE(pad.lines().value(0).toMap()["state"].toString(), QString("ok"));
        QTest::qWait(300);
        QCOMPARE(server.requests, 1);
        QVERIFY(pad.lines().value(1).toMap()["aiHint"].toBool());
        pad.setCursorLine(2);
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(server.body()["messages"].toArray()[1].toObject()["content"].toString(),
                 QString("Trinkgeld N1 Prozent auf N2 Euro"));
    }

    // Digits calc cannot hide keep the line at home.
    void hiddenDigitsAreNeverSent() {
        Setup s(m_dir.path(), 200, says("N1 * 2"));
        s.pad.setText("Rechnung A4711 über 50 Euro\nPasswort hunter2 und 5 Versuche\nKonto2 = 850\nKonto2 für ein halbes Jahr\n");
        s.pad.setCursorLine(4);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        for (int i : {0, 1, 3}) {
            QCOMPARE(s.line(i)["state"].toString(), QString("error"));
            QVERIFY2(s.line(i)["message"].toString().contains("not sent to the AI"), qPrintable(s.line(i)["message"].toString()));
        }
        QFile cache(m_dir.filePath("ai-cache.json"));
        if (cache.open(QIODevice::ReadOnly)) {
            const QByteArray all = cache.readAll();
            QVERIFY(!all.contains("4711") && !all.contains("hunter2") && !all.contains("Konto2"));
        }
    }

    // A "this time" answer to a number question also holds for the line
    // the AI wrote for it.
    void thisTimeAnswersHoldForTheAiLine() {
        Setup s(m_dir.path(), 200, says("N1 EUR * 6"));
        s.pad.setText("Rechnung 1,000 Euro für ein halbes Jahr\n");
        s.pad.setCursorLine(1);
        const QVariantList questions = s.line(0)["questions"].toList();
        QVERIFY2(!questions.isEmpty(), qPrintable(s.line(0)["state"].toString() + " " + s.line(0)["message"].toString()));
        const QVariantMap q = questions.first().toMap();
        const QVariantList options = q["options"].toList();
        QVERIFY(!options.isEmpty());
        s.pad.answer(0, q["key"].toString(), options.first().toString(), false);
        QTRY_VERIFY2(s.line(0)["state"].toString() == QString("ok"),
                     qPrintable(s.line(0)["state"].toString() + " " + s.line(0)["message"].toString()));
        QVERIFY(s.line(0)["ai"].toBool());
        QCOMPARE(s.server.requests, 1);
    }

    // The cache: answers of another model are not used, the same wording
    // with and without a name are two questions, and it stays small.
    void theCacheKnowsItsModelNamesAndSize() {
        {
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", "other/model"},
                                                 {"entries", QJsonObject{{"N1 Prozent Mehrwertsteuer auf N2",
                                                                          QJsonObject{{"understood", true}, {"expression", "N1"}}}}}})
                           .toJson());
        }
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
            QCOMPARE(s.server.requests, 1);
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1"));
            s.pad.setText("Miete für 6 Monate\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("Miete für N1 Monate"));
            QTRY_VERIFY(s.line(0)["state"].toString() != QString("asking"));
            s.pad.setText("Miete = 850\nMiete für 6 Monate\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.server.requests, 2);
            QCOMPARE(s.sent(), QString("Miete für N1 Monate\n(names: Miete)"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            QJsonObject entries;
            for (int i = 0; i < 2100; ++i)
                entries.insert(QStringLiteral("Satz Nummer N1 Variante %1").arg(QString(QChar(i % 26 + 97)) + QChar(i / 26 % 26 + 97) + QChar(i / 676 + 97)),
                               QJsonObject{{"understood", false}, {"expression", ""}});
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", Ai::defaultModel()}, {"entries", entries}}).toJson());
        }
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
        }
        QFile file(m_dir.filePath("ai-cache.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(file.readAll()).object()["entries"].toObject().size() <= 2000);
    }

    // The key goes to the keyring trimmed, to the client as it is, and into
    // no file; an empty key is refused, removing has its own call.
    void theKeyIsStoredOnlyInTheKeyring() {
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(m_dir.filePath("settings.json"));
        QStringList stored;
        bool accept = true;
        pad.setKeyStore([] { return QString(); }, [&](const QString &k) { stored << k; return accept; });
        pad.setAi(&client);
        QVERIFY(!pad.aiHasKey());
        QVERIFY(!pad.setAiKey(""));
        QVERIFY(!pad.setAiKey("   "));
        QVERIFY(stored.isEmpty());
        QVERIFY(pad.setAiKey("  sk-or-secret-xyz  "));
        QCOMPARE(stored, QStringList{"sk-or-secret-xyz"});
        QVERIFY(pad.aiHasKey());
        pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(server.requests, 1);
        QVERIFY(QString::fromLatin1(server.headers()).contains("Authorization: Bearer sk-or-secret-xyz\r", Qt::CaseInsensitive)
                || server.headers().endsWith("Bearer sk-or-secret-xyz"));
        QTRY_COMPARE(pad.lines().value(0).toMap()["state"].toString(), QString("ok"));
        pad.setAiEnabled(false);
        pad.setAiEnabled(true);
        // In no file of calc: neither the key nor a typed number.
        for (const QFileInfo &f : QDir(m_dir.path()).entryInfoList(QDir::Files)) {
            QFile file(f.absoluteFilePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray all = file.readAll();
            QVERIFY2(!all.contains("sk-or-secret"), qPrintable(f.fileName()));
            if (f.fileName() == "ai-cache.json")
                QVERIFY(!all.contains("240") && !all.contains("19 "));
        }
        // The keyring refuses: nothing changes.
        accept = false;
        QVERIFY(!pad.setAiKey("other"));
        QVERIFY(pad.aiHasKey());
        accept = true;
        QVERIFY(pad.removeAiKey());
        QCOMPARE(stored.last(), QString());
        QVERIFY(!pad.aiHasKey());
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
