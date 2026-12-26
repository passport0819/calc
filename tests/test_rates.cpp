#include <QtTest>

#include <ctime>

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <sys/stat.h>

#include <algorithm>

#include "calcengine.h"
#include "converter.h"
#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "real.h"
#include "testregistry.h"

// The shared exchange rate table (0.5.0): the converter and the notepad
// calculate with the same rates, the notepad understands currencies in
// German and English and says how old the rates of every currency result
// are. Every table reads files from a temp dir and never the network.
class RateTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    static void writeFile(const QString &path, const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }

    static QByteArray ecbJson(const QString &date, const QDateTime &fetched, const QJsonObject &rates) {
        QJsonObject root{{"amount", 1.0}, {"base", "EUR"}, {"date", date}, {"rates", rates}};
        if (fetched.isValid())
            root.insert("fetched", fetched.toString(Qt::ISODate));
        return QJsonDocument(root).toJson();
    }

    static QByteArray marketJson(const QString &date, const QDateTime &fetched, const QJsonObject &eur) {
        QJsonObject root{{"date", date}, {"eur", eur}};
        if (fetched.isValid())
            root.insert("fetched", fetched.toString(Qt::ISODate));
        return QJsonDocument(root).toJson();
    }

    // Round numbers, so every expected result can be checked by hand.
    static QJsonObject ecbRates() {
        return QJsonObject{{"USD", 1.25}, {"CHF", 0.8}, {"GBP", 0.5}, {"JPY", 160}};
    }
    static QJsonObject marketRates() {
        // usd differs from the ECB on purpose: the ECB wins.
        return QJsonObject{{"afn", 80}, {"btc", 0.00001}, {"kwd", 0.4}, {"usd", 7}, {"dem", 3}, {"zzq", 1}};
    }

    // A table on fresh caches (ECB Nov 11, market Nov 12, 2026).
    static RateTable *table(const QString &dir, const QDateTime &fetched = QDateTime::currentDateTimeUtc(),
                            const QString &ecbDate = "2026-11-11", const QString &marketDate = "2026-11-12") {
        writeFile(dir + "/rates.json", ecbJson(ecbDate, fetched, ecbRates()));
        writeFile(dir + "/rates-market.json", marketJson(marketDate, fetched, marketRates()));
        return new RateTable(dir, QUrl::fromLocalFile(dir + "/unreachable.json"),
                             QUrl::fromLocalFile(dir + "/unreachable-market.json"), QString());
    }

    // The number at the start of a result: "1,250 $" -> 1250.
    static double valueOf(const QString &result) {
        static const QRegularExpression number(QStringLiteral("-?[0-9][0-9,]*(\\.[0-9]+)?(e[+-]?[0-9]+)?"));
        QString text = number.match(result).captured(0);
        text.remove(',');
        bool ok = false;
        const double v = text.toDouble(&ok);
        return ok ? v : qQNaN();
    }

    static bool near(double a, double b) {
        return qAbs(a - b) <= 1e-9 * qMax(1.0, qAbs(b));
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    // G61: both calculate with the same numbers; the ECB wins.
    void converterAndNotepadAgree() {
        QTemporaryDir dir;
        // libqalculate's full market list as shipped, plus a fresh ECB answer.
        QFile shipped("/usr/share/qalculate/rates.json");
        if (!shipped.open(QIODevice::ReadOnly))
            QSKIP("libqalculate's rates are not installed");
        QJsonObject market = QJsonDocument::fromJson(shipped.readAll()).object();
        market.insert("fetched", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        writeFile(dir.filePath("rates-market.json"), QJsonDocument(market).toJson());
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-13", QDateTime::currentDateTimeUtc(),
                          QJsonObject{{"USD", 1.1052}, {"JPY", 172.43}, {"GBP", 0.8406}, {"CHF", 0.9301},
                                      {"KRW", 1617.5}, {"ISK", 141.3}, {"TRY", 46.9}, {"ZAR", 20.12}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Converter converter(&rates);

        QCOMPARE(rates.find("USD")->text, QString("1.1052"));
        QCOMPARE(rates.find("USD")->source, RateTable::Ecb);
        QCOMPARE(rates.find("AFN")->source, RateTable::Market);
        QVERIFY(!rates.find("DEM")); // fixed, stays libqalculate's

        const QVariantList units = converter.units(Converter::Currency);
        qInfo("converter currencies: %lld, table: %lld", qlonglong(units.size()), qlonglong(rates.rates().size()));
        QVERIFY(units.size() >= 140);
        int compared = 0;
        for (const QVariant &unit : units) {
            const QString code = unit.toMap().value("abbreviation").toString();
            const RateTable::Rate *rate = rates.find(code);
            QVERIFY2(rate, qPrintable(code));
            // The notepad: 1000 EUR in this currency, to 12 significant digits.
            const Qalc::Result r = Qalc::instance().evaluate(QStringLiteral("1000 EUR to ") + code);
            QVERIFY2(r.ok, qPrintable(code + ": " + r.error));
            const Real expected = rate->perEuro * Real(1000);
            const QString notepad = r.text.section(' ', 0, 0).remove(',');
            const Real got = Real::parse(notepad);
            // Up to the last digit the notepad shows (currencies round to cents).
            const int dot = notepad.indexOf('.');
            // (plus a hair: the table's decimal is not exact in binary)
            const Real lastDigit = Real::parse(QStringLiteral("0.5000001e-%1").arg(dot < 0 ? 0 : notepad.size() - dot - 1));
            const Real tolerance = std::max(expected * Real::parse("5e-12"), lastDigit);
            QVERIFY2((got - expected).abs() <= tolerance,
                     qPrintable(code + ": notepad " + r.text + ", table " + expected.toString(20)));
            ++compared;
        }
        QCOMPARE(compared, units.size());

        // The converter's conversions use the same rates: EUR → each currency.
        int eur = -1;
        for (int i = 0; i < units.size(); ++i)
            if (units.at(i).toMap().value("abbreviation") == "EUR")
                eur = i;
        QVERIFY(eur >= 0);
        int checked = 0;
        for (int i = 0; i < units.size(); ++i) {
            const QString code = units.at(i).toMap().value("abbreviation").toString();
            if (code == "EUR")
                continue;
            converter.setFromUnit(eur);
            converter.setToUnit(i);
            converter.press("CE");
            for (const QChar digit : QStringLiteral("1000"))
                converter.press(QString(digit));
            const Qalc::Result r = Qalc::instance().evaluate(QStringLiteral("1000 EUR to ") + code);
            const double notepad = valueOf(r.text);
            const double shown = valueOf(converter.toValue());
            // The converter rounds to the minor units; the notepad does not.
            const double unit = std::pow(10.0, -(code == "BTC" ? 8 : 3));
            QVERIFY2(qAbs(shown - notepad) <= qMax(unit, 0.0051 * (shown < 1e9 ? 1 : shown / 1e9)),
                     qPrintable(code + ": converter " + converter.toValue() + ", notepad " + r.text));
            ++checked;
        }
        QCOMPARE(checked, units.size() - 1);
    }

    // G63: currencies in the notepad, German and English.
    void notepadCalculatesWithCurrencies_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<double>("expected");
        QTest::addColumn<QString>("rates");
        const QString ecb = "ECB rates of Nov 11, 2026";
        const QString market = "market rates of Nov 12, 2026";
        const QString both = "ECB and market rates of Nov 11, 2026";
        const QString none;
        const QList<std::tuple<const char *, double, QString>> cases = {
            {"100 Euro in Dollar", 125, ecb},
            {"100 € in $", 125, ecb},
            {"100 euros to dollars", 125, ecb},
            {"$20 in €", 16, ecb},
            {"100 USD nach EUR", 80, ecb},
            {"100 US-Dollar in Euro", 80, ecb},
            {"50 Franken in Euro", 62.5, ecb},
            {"10 Schweizer Franken in €", 12.5, ecb},
            {"100 EUR to CHF", 80, ecb},
            {"20 £ in €", 40, ecb},
            {"10 Pfund Sterling in Euro", 20, ecb},
            {"1000 Yen in Euro", 6.25, ecb},
            {"1000 ¥ in €", 6.25, ecb},
            {"1 Bitcoin in Euro", 100000, market},
            {"0,5 BTC in €", 50000, market},
            {"100 AFN nach EUR", 1.25, market},
            {"1 KWD in EUR", 2.5, market},
            {"100 USD in AFN", 6400, both},
            {"5 € + 3 €", 8, none},
            {"5 € + 2,50 $", 7, ecb},
            {"19 % von 340 €", 64.6, none},
            {"3 × 4,50 €", 13.5, none},
            {"100 € / 4", 25, none},
            {"2 × 50 USD in CHF", 64, ecb},
            {"5 € pro kg × 3 kg", 15, none},
            {"100 € / 5 $", 25, ecb}, // a ratio of two amounts: 5 $ = 4 €
            {"5 Cent in Euro", 0.05, none},
            {"250 ct in €", 2.5, none},
            // Only the money of a price is converted.
            {"2 €/kg in $", 2.5, ecb},
            {"0,25 $/kWh in €", 0.2, ecb},
            {"2 €/kg in lb", 0.90718474, none},
            {"1 €/kg in DM", 1.95583, "fixed euro rate"},
            {"100 DEM in EUR", 51.12918811962185, "fixed euro rate"},
        };
        for (const auto &[input, expected, rates] : cases)
            QTest::newRow(input) << QString::fromUtf8(input) << expected << rates;
    }

    void notepadCalculatesWithCurrencies() {
        QFETCH(QString, input);
        QFETCH(double, expected);
        QFETCH(QString, rates);
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText(input);
        const QVariantMap map = pad.lines().constFirst().toMap();
        QCOMPARE(map.value("state").toString(), QString("ok"));
        const QString result = map.value("result").toString();
        // Money is shown like the converter shows it: cents, the sign after.
        const double shown = std::round(expected * 100) / 100;
        QVERIFY2(near(valueOf(result), shown) || near(valueOf(result), expected), qPrintable(input + " -> " + result));
        qInfo("%s -> %s", qPrintable(input), qPrintable(result));
        QCOMPARE(map.value("rates").toString(), rates);
        QCOMPARE(map.value("ratesShort").toString().isEmpty(), rates.isEmpty());
    }

    void notepadNamesAndReferences() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("Miete = 850 €\nMiete × 12\nMiete × 12 in Dollar\nUrlaub = 200 $\nUrlaub + Miete");
        auto value = [&pad](int i) { return valueOf(pad.lines().at(i).toMap().value("result").toString()); };
        QVERIFY(near(value(0), 850));
        QVERIFY(near(value(1), 10200));
        QVERIFY(near(value(2), 12750));
        QCOMPARE(pad.lines().at(2).toMap().value("ratesShort").toString(), QString("Nov 11"));
        QVERIFY(near(value(4), 160 + 850)); // in the first currency typed: 200 $ = 160 €
        QVERIFY(pad.lines().at(4).toMap().value("result").toString().contains("$")
                || pad.lines().at(4).toMap().value("result").toString().contains("€"));
        QVERIFY(!pad.lines().at(4).toMap().value("rates").toString().isEmpty());
    }

    // NPEN-11: lines kept from before a change give exactly what a fresh
    // notepad calculates, also with money, and new rates reach every line.
    void keptMoneyLinesEqualFreshOnes() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        QStringList lines = {"Miete = 850 €", "Strom = 60 €", "Miete + Strom", "Miete × 12 in $", "Urlaub = 200 $",
                             "Urlaub + Miete", "100 € in CHF", "5 CHF + 3", "Total = Miete + Urlaub", "Total in £"};
        Notepad pad(dir.filePath("settings.json"));
        auto check = [&](const QString &step) {
            pad.edit(lines.join('\n'), 0);
            Notepad fresh(dir.filePath("settings.json"));
            fresh.restoreState(pad.saveState());
            QCOMPARE(fresh.lines().size(), pad.lines().size());
            for (int i = 0; i < pad.lines().size(); ++i)
                QVERIFY2(pad.lines().at(i) == fresh.lines().at(i),
                         qPrintable(QString("%1, line %2: %3 vs %4")
                                        .arg(step)
                                        .arg(i)
                                        .arg(pad.lines().at(i).toMap().value("result").toString(),
                                             fresh.lines().at(i).toMap().value("result").toString())));
        };
        check("start");
        lines[0] = "Miete = 900 €";
        check("rent changed");
        lines[4] = "Urlaub = 300 $";
        check("holiday changed");
        lines.insert(0, "Urlaub = 1 €");
        check("line inserted at the top");
        // Other rates (the table loads them anew): a line calculated again
        // uses them, also when its text and names did not change.
        const QString before = pad.lines().at(4).toMap().value("result").toString();
        QJsonObject other = ecbRates();
        other.insert("USD", 2.0);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-13", QDateTime::currentDateTimeUtc(), other));
        t.reset();
        t.reset(new RateTable(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                              QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString()));
        lines[0] = "Urlaub = 2 €"; // a line the dollar lines below do not use
        check("new rates");
        QVERIFY2(pad.lines().at(4).toMap().value("result").toString() != before, qPrintable(before));
    }

    // "Pfund" asks, and pound sterling is one of the answers now.
    void pfundOffersSterling() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("10 Pfund in Euro");
        QVariantMap map = pad.lines().constFirst().toMap();
        QCOMPARE(map.value("state").toString(), QString("question"));
        const QVariantMap question = map.value("questions").toList().constFirst().toMap();
        QVERIFY(question.value("options").toStringList().contains("GBP"));
        QVERIFY(question.value("labels").toStringList().contains("pound sterling (GBP)"));
        pad.answer(0, "pfund", "GBP", false);
        map = pad.lines().constFirst().toMap();
        QCOMPARE(map.value("state").toString(), QString("ok"));
        QVERIFY(near(valueOf(map.value("result").toString()), 20));
        // NPDE-11: answered always, the line says it is pound sterling.
        pad.setText("10 Pfund in Euro\n2 Pfund");
        pad.answer(1, "pfund", "GBP", true);
        map = pad.lines().at(1).toMap();
        QCOMPARE(map.value("result").toString(), QString("2 £"));
        QCOMPARE(map.value("remembered").toList().constFirst().toMap().value("label").toString(),
                 QString("Pfund is pound sterling (GBP)"));
    }

    // NPEN-2, NPEN-10 with money: a negative amount from the history reads
    // back as itself, and a key that would leave a conversion calc cannot
    // read does nothing.
    void moneyReadsBackAndKeysStayReadable() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        CalcEngine calc;
        Notepad pad(dir.filePath("settings.json"));
        pad.setCalculator(&calc);
        QSignalSpy inserted(&pad, &Notepad::insertRequested);
        pad.setText("1000 € - 2234,5 €");
        const QVariantMap source = pad.lines().constFirst().toMap();
        QCOMPARE(source.value("result").toString(), QString("−1,234.50 €"));
        calc.addNotepadEntry("1000 € - 2234,5 €", source.value("result").toString(), source.value("number").toString());
        QVERIFY(pad.insertHistory(0));
        const QString text = inserted.constFirst().constFirst().toString();
        pad.setText(text + "\n10 € + " + text);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("−1,234.50 €"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("−1,224.50 €"));
        // ± works on a currency conversion; x² of money has no reading.
        pad.setText("100 € in USD");
        QVariantMap r = pad.applyKey("negate", 12);
        QCOMPARE(r.value("text").toString(), QString("−(100 €)"));
        QVERIFY(pad.applyKey("square", 12).isEmpty());
    }

    // G65: currency nonsense is never a number.
    void currencyNonsense_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("state");
        const QList<QPair<const char *, const char *>> cases = {
            {"5 EUR in kg", "error"},
            {"5 € in m", "error"},
            {"100 XYZ", "error"},
            {"100 xyz", "error"},
            {"5 GBX", "error"},
            {"all", "note"},
            {"all 5", "error"},
            {"top 5", "error"},
            {"5 mad", "error"},
            {"try 3", "error"},
            {"5 € × 3 $", "error"},
            {"5 € ^ 2", "error"},
            {"5 CHF in", "partial"},
            {"Euro", "note"},
            {"100 € in Brot", "error"},
            {"5 Rand", "error"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void currencyNonsense() {
        QFETCH(QString, input);
        QFETCH(QString, state);
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText(input);
        const QVariantMap map = pad.lines().constFirst().toMap();
        QCOMPARE(map.value("state").toString(), state);
        if (state == "error")
            QVERIFY2(map.value("result").toString().isEmpty(), qPrintable(map.value("result").toString()));
    }

    // "5 cent" is money, never c·e·n·t (a speed) as libqalculate alone reads it.
    void centIsMoney() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("5 cent\n5 Cent + 1 €");
        const QString first = pad.lines().at(0).toMap().value("result").toString();
        QVERIFY2(!first.contains("m") && !first.contains("s"), qPrintable(first));
        QVERIFY(near(valueOf(pad.lines().at(1).toMap().value("result").toString()), 1.05)
                || near(valueOf(pad.lines().at(1).toMap().value("result").toString()), 105));
    }

    // A currency without a rate says so instead of calculating.
    void currencyWithoutRate() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.25}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), QJsonObject{{"afn", 80}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("5 Franken in Euro\n5 CHF\n5 $ in €");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(0).toMap().value("message").toString(), QString("No exchange rate for “Franken”"));
        // An upper-case code without a rate is just an unknown word.
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(2).toMap().value("state").toString(), QString("ok"));
    }

    // G68: libqalculate's warning about old rates refuses nothing.
    void oldRatesStillCalculate() {
        QTemporaryDir dir;
        const QDate old = QDate::currentDate().addDays(-46);
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), old.toString(Qt::ISODate),
                                          old.toString(Qt::ISODate)));
        // Files 46 days old as well, like rates that were never refreshed.
        for (const QString &name : QStringList{"eurofxref-daily.xml", "rates.json", "btc.json"}) {
            QFile file(t->qalculateDir() + "/" + name);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-46), QFileDevice::FileModificationTime));
        }
        Qalc::instance().loadRates(t->qalculateDir(), {{"USD", {"ECB", old}}, {"AFN", {"market", old}}});
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in $\n100 AFN in EUR");
        for (int i = 0; i < 2; ++i) {
            const QVariantMap map = pad.lines().at(i).toMap();
            QCOMPARE(map.value("state").toString(), QString("ok"));
            QVERIFY(map.value("rates").toString().contains(QString::number(old.year())));
        }
    }

    // G67: new rates recalculate the notepad and the converter at once.
    void newRatesRecalculate() {
        QTemporaryDir dir, server;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc().addDays(-2), ecbRates()));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc().addDays(-2), marketRates()));
        // New answers with at least half of the currencies each (fewer
        // would be refused as broken): CHF and the market's USD, DEM, ZZQ go.
        writeFile(server.filePath("ecb.json"),
                  ecbJson("2026-11-13", QDateTime(), QJsonObject{{"USD", 2.0}, {"GBP", 0.5}, {"JPY", 160}}));
        writeFile(server.filePath("market.json"),
                  marketJson("2026-11-14", QDateTime(), QJsonObject{{"afn", 100}, {"btc", 0.00001}, {"kwd", 0.4}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("ecb.json")),
                        QUrl::fromLocalFile(server.filePath("market.json")), QString());
        Converter converter(&rates);
        Notepad pad(dir.filePath("settings.json"));
        connect(&rates, &RateTable::ratesChanged, &pad, &Notepad::ratesChanged);
        pad.setText("100 € in $\n100 € in AFN");
        QVERIFY(near(valueOf(pad.lines().at(0).toMap().value("result").toString()), 125));
        QVERIFY(rates.loading()); // both caches are two days old
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(near(valueOf(pad.lines().at(0).toMap().value("result").toString()), 200));
        QVERIFY(near(valueOf(pad.lines().at(1).toMap().value("result").toString()), 10000));
        QCOMPARE(pad.lines().at(0).toMap().value("ratesShort").toString(), QString("Nov 13"));
        converter.press("1");
        QCOMPARE(converter.toValue(), QString("2")); // whole amounts without decimals, like Windows
        converter.press(".");
        converter.press("2");
        QCOMPARE(converter.toValue(), QString("2.40"));
        // Both sources answered. (The answers carry fixed dates, so by now
        // they may be called outdated; that has its own test.)
        QVERIFY2(!converter.ratesStatus().startsWith("Offline") && !converter.ratesStatus().startsWith("Updating"),
                 qPrintable(converter.ratesStatus()));
        // CHF and the others went away with the new answers.
        QVERIFY(!rates.find("CHF"));
        QCOMPARE(converter.units(Converter::Currency).size(), 7); // EUR USD GBP JPY AFN BTC KWD
        pad.setText("5 CHF");
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("error"));
    }

    // G66: libqalculate reads calc's own directory, which holds the table.
    void libqalculateReadsCalcsDirectory() {
        // Qalculate!'s own rate files (here a poisoned one: 1 EUR = 999 USD)
        // are never read, wherever HOME and XDG_DATA_HOME point.
        QTemporaryDir dir, home;
        QVERIFY(QDir().mkpath(home.filePath(".local/share/qalculate")));
        for (const QString &sub : QStringList{".local/share/qalculate/rates.json", ".local/share/qalculate/eurofxref-daily.xml"})
            writeFile(home.filePath(sub), sub.endsWith("json")
                                              ? QByteArray("{\"date\":\"2026-11-14\",\"eur\":{\"usd\":999,\"chf\":999}}")
                                              : QByteArray("<Cube time='2026-11-14'><Cube currency='USD' rate='999'/></Cube>"));
        const QByteArray oldHome = qgetenv("HOME"), oldData = qgetenv("XDG_DATA_HOME");
        qputenv("HOME", home.path().toUtf8());
        qputenv("XDG_DATA_HOME", home.filePath(".local/share").toUtf8());
        QScopedPointer<RateTable> t(table(dir.path()));
        const Qalc::Result usd = Qalc::instance().evaluate("100 EUR to USD");
        qputenv("HOME", oldHome);
        if (oldData.isEmpty())
            qunsetenv("XDG_DATA_HOME");
        else
            qputenv("XDG_DATA_HOME", oldData);
        QVERIFY(usd.ok);
        QVERIFY2(usd.text.startsWith("125 "), qPrintable(usd.text));
        QCOMPARE(QString::fromLocal8Bit(qgetenv("QALCULATE_USER_DIR")), t->qalculateDir());
        QFile xml(t->qalculateDir() + "/eurofxref-daily.xml");
        QVERIFY(xml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(xml.readAll());
        QVERIFY(text.contains("currency='USD' rate='1.25'"));
        QVERIFY(text.contains("currency='AFN' rate='80'"));
        QVERIFY(!text.contains("currency='DEM'"));
        QFile btc(t->qalculateDir() + "/btc.json");
        QVERIFY(btc.open(QIODevice::ReadOnly));
        QVERIFY(btc.readAll().contains("\"amount\":\"100000\""));
        QVERIFY(!QFile::exists(t->qalculateDir() + "/nrby.json"));
        QCOMPARE(t->ecbUrl(), QUrl::fromLocalFile(dir.filePath("unreachable.json")));
    }

    // G66/G67 against the real sources, only on request (CALC_LIVE_NET=1):
    // both answers arrive, parse, and fill one table. Run inside a sandbox
    // that lets only the two addresses through, a third address would be
    // reported as a violation. A proxy in the environment is used if set.
    void liveSources() {
        if (!qEnvironmentVariableIsSet("CALC_LIVE_NET"))
            QSKIP("set CALC_LIVE_NET=1 to fetch the real rates");
        const QUrl proxy(qEnvironmentVariable("HTTPS_PROXY"));
        if (proxy.isValid() && !proxy.host().isEmpty())
            QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, proxy.host(), proxy.port(3128),
                                                             proxy.userName(QUrl::FullyDecoded), proxy.password(QUrl::FullyDecoded)));
        QTemporaryDir dir;
        RateTable rates(dir.path(), {}, {}, QString());
        QVERIFY(rates.loading());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 30000);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        QVERIFY(!rates.offline());
        QVERIFY(QFile::exists(dir.filePath("rates.json")));
        QVERIFY(QFile::exists(dir.filePath("rates-market.json")));
        int ecb = 0, market = 0;
        for (const RateTable::Rate &rate : rates.rates())
            (rate.source == RateTable::Ecb ? ecb : market)++;
        qInfo("live: ECB %s, %d currencies (with EUR); market %s, %d currencies",
              qPrintable(rates.date(RateTable::Ecb).toString(Qt::ISODate)), ecb,
              qPrintable(rates.date(RateTable::Market).toString(Qt::ISODate)), market);
        QVERIFY(ecb >= 25);
        QVERIFY(market >= 120);
        const Qalc::Result r = Qalc::instance().evaluate("100 EUR to USD");
        QVERIFY(r.ok);
        qInfo("live: 100 EUR = %s (%s, %s)", qPrintable(r.text), qPrintable(r.ratesSource),
              qPrintable(r.ratesDate.toString(Qt::ISODate)));
        QCOMPARE(r.ratesSource, QString("ECB"));
    }

    // ---- Findings of the review (14.11.2026) ----

    // Rates written as 2e+07 or 2e-05 by a JSON library reach libqalculate
    // in plain notation, so notepad and converter agree.
    void exponentRatesArePlain() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(),
                          QJsonObject{{"USD", 1.25}, {"CHF", 3e6}, {"GBP", 2e-5}, {"JPY", 160}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        QCOMPARE(rates.find("CHF")->text, QString("3000000"));
        QCOMPARE(rates.find("GBP")->text, QString("0.00002"));
        QFile xml(rates.qalculateDir() + "/eurofxref-daily.xml");
        QVERIFY(xml.open(QIODevice::ReadOnly));
        QVERIFY(!xml.readAll().contains("e+"));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("1 € in CHF\n1000 € in GBP");
        QVERIFY2(near(valueOf(pad.lines().at(0).toMap().value("result").toString()), 3e6),
                 qPrintable(pad.lines().at(0).toMap().value("result").toString()));
        QVERIFY2(near(valueOf(pad.lines().at(1).toMap().value("result").toString()), 0.02),
                 qPrintable(pad.lines().at(1).toMap().value("result").toString()));
    }

    // A broken, foreign or implausible answer changes nothing and is not kept.
    void implausibleAnswersChangeNothing_data() {
        QTest::addColumn<QByteArray>("ecbAnswer");
        QTest::addColumn<QByteArray>("marketAnswer");
        const QJsonObject four{{"USD", 9.0}, {"CHF", 9.0}, {"GBP", 9.0}, {"JPY", 9.0}};
        QTest::newRow("date in the future") << ecbJson("2099-12-31", QDateTime(), four)
                                            << marketJson("2099-12-31", QDateTime(), marketRates());
        QTest::newRow("too few currencies")
            << ecbJson("2026-11-13", QDateTime(), QJsonObject{{"USD", 9.0}})
            << marketJson("2026-11-13", QDateTime(), QJsonObject{{"aed", 4.2}, {"afn", 9}});
        QTest::newRow("absurd rate") << ecbJson("2026-11-13", QDateTime(), QJsonObject{{"USD", 1e300}, {"CHF", 9.0}, {"GBP", 9.0}, {"JPY", 9.0}})
                                     << QByteArray("not json");
    }

    void implausibleAnswersChangeNothing() {
        QFETCH(QByteArray, ecbAnswer);
        QFETCH(QByteArray, marketAnswer);
        QTemporaryDir dir, server;
        // Caches two days old, so both sources are asked.
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc().addDays(-2)));
        QFile cache(dir.filePath("rates.json"));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        const QByteArray before = cache.readAll();
        cache.close();
        t.reset();
        writeFile(server.filePath("ecb.json"), ecbAnswer);
        writeFile(server.filePath("market.json"), marketAnswer);
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("ecb.json")),
                        QUrl::fromLocalFile(server.filePath("market.json")), QString());
        Converter converter(&rates);
        const int currencies = converter.units(Converter::Currency).size();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QCOMPARE(rates.find("USD")->text, QString("1.25"));
        QCOMPARE(rates.date(RateTable::Ecb), QDate(2026, 11, 11));
        QCOMPARE(converter.units(Converter::Currency).size(), currencies);
        QVERIFY(rates.offline());
        QVERIFY(converter.ratesStatus().startsWith("Offline"));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        QCOMPARE(cache.readAll(), before);
    }

    // An answer older than the rates in use keeps them and counts as asked.
    void olderAnswerKeepsTheRates() {
        QTemporaryDir dir, server;
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc().addDays(-2)));
        t.reset();
        writeFile(server.filePath("ecb.json"),
                  ecbJson("2026-11-01", QDateTime(), QJsonObject{{"USD", 9.0}, {"CHF", 9.0}, {"GBP", 9.0}, {"JPY", 9.0}}));
        writeFile(server.filePath("market.json"), marketJson("2026-11-01", QDateTime(), marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("ecb.json")),
                        QUrl::fromLocalFile(server.filePath("market.json")), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QCOMPARE(rates.find("USD")->text, QString("1.25"));
        QVERIFY(!rates.offline());
        rates.refreshIfStale();
        QVERIFY(!rates.loading()); // asked today already
    }

    // The ECB wins unless its rates are much older than the market's.
    void muchOlderEcbRatesGiveWay() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), "2026-10-01", "2026-11-12"));
        QCOMPARE(t->find("USD")->source, RateTable::Market);
        QCOMPARE(t->find("USD")->text, QString("7"));
        QCOMPARE(t->find("CHF")->source, RateTable::Ecb); // the market has no CHF
        t.reset();
        // A weekend apart: the ECB still wins.
        QTemporaryDir dir2;
        QScopedPointer<RateTable> t2(table(dir2.path(), QDateTime::currentDateTimeUtc(), "2026-11-13", "2026-11-15"));
        QCOMPARE(t2->find("USD")->source, RateTable::Ecb);
    }

    // A download time in the future (a wrong clock) does not freeze the rates.
    void futureDownloadTimeIsStale() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc().addYears(1)));
        QVERIFY(t->loading());
    }

    // "Offline" belongs to the two currencies shown.
    void offlineOnlyForThePairShown() {
        QTemporaryDir dir, server;
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), ecbRates()));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc().addDays(-2), marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("none.json")),
                        QUrl::fromLocalFile(server.filePath("none.json")), QString());
        Converter converter(&rates);
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(rates.offline());
        // EUR → USD: the ECB's cache is fresh, so it was not asked and did not fail.
        QVERIFY2(!converter.ratesStatus().startsWith("Offline"), qPrintable(converter.ratesStatus()));
        const QVariantList units = converter.units(Converter::Currency);
        for (int i = 0; i < units.size(); ++i)
            if (units.at(i).toMap().value("abbreviation") == "AFN")
                converter.setToUnit(i);
        QVERIFY(converter.ratesStatus().startsWith("Offline"));
    }

    // 0.12.1 (release audit F-022): calc and a further window share the
    // cache. Rates another window fetched meanwhile are taken from it; the
    // sources are not asked a second time that day.
    void ratesAnotherWindowFetchedAreTaken() {
        QTemporaryDir dir;
        const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-2);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", old, ecbRates()));
        writeFile(dir.filePath("rates-market.json"), marketJson("2026-11-12", old, marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                        QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString(), RateTable::StartLater);
        QCOMPARE(rates.find("USD")->text, QString("1.25"));
        // The other window fetches and writes the cache.
        QJsonObject newer = ecbRates();
        newer.insert("USD", 1.5);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-13", QDateTime::currentDateTimeUtc(), newer));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-13", QDateTime::currentDateTimeUtc(), marketRates()));
        rates.start();
        QVERIFY(!rates.loading());
        QCOMPARE(rates.find("USD")->text, QString("1.5"));
        QVERIFY(!rates.offline());
    }

    // PR #5 review: a cache another window wrote later can still hold rates
    // of an earlier day (an answer that was late on its way). Those would
    // replace newer rates, which an answer to this window never does
    // (onReply's "older"): they are not taken, the source is asked instead.
    void olderRatesAnotherWindowWroteAreNotTaken() {
        QTemporaryDir dir;
        const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-2);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", old, ecbRates()));
        writeFile(dir.filePath("rates-market.json"), marketJson("2026-11-12", old, marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                        QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString(), RateTable::StartLater);
        QCOMPARE(rates.find("USD")->text, QString("1.25"));
        QJsonObject earlier = ecbRates();
        earlier.insert("USD", 1.5);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-09", QDateTime::currentDateTimeUtc(), earlier));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-10", QDateTime::currentDateTimeUtc(), marketRates()));
        rates.start();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QCOMPARE(rates.find("USD")->text, QString("1.25"));
    }

    // 0.13.0: the hourly check follows the wall clock. A QTimer counts only
    // the time the machine is awake, so a calc left open over a weekend of
    // suspend kept Friday's rates for up to an hour after waking. The
    // minute check catches up as soon as a whole hour has passed on the
    // clock, asleep or not.
    void checkAfterSleepFollowsTheClock() {
        QTemporaryDir dir, server;
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), ecbRates()));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), marketRates()));
        writeFile(server.filePath("ecb.json"),
                  ecbJson("2026-11-13", QDateTime(), QJsonObject{{"USD", 2.0}, {"GBP", 0.5}, {"JPY", 160}}));
        writeFile(server.filePath("market.json"),
                  marketJson("2026-11-14", QDateTime(), QJsonObject{{"afn", 100}, {"btc", 0.00001}, {"kwd", 0.4}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("ecb.json")),
                        QUrl::fromLocalFile(server.filePath("market.json")), QString());
        QVERIFY(!rates.loading()); // fresh caches: nothing to fetch
        const QDateTime start = QDateTime::currentDateTimeUtc();
        const auto realTime = qScopeGuard([] { RateTable::setNow({}); });

        // Awake, a minute later: nothing is asked.
        RateTable::setNow(start.addSecs(60));
        rates.checkClock();
        QVERIFY(!rates.loading());

        // The lid was closed for two days: the next minute check fetches.
        RateTable::setNow(start.addDays(2));
        rates.checkClock();
        const bool fetched = rates.loading();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QCOMPARE(rates.find("USD")->text, QString("2"));

        // The clock set back by a day counts as a check due too, never as
        // a wait of a day.
        RateTable::setNow(start.addDays(1));
        rates.checkClock();
        const bool fetchedAgain = rates.loading();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(fetched);
        QVERIFY(fetchedAgain);
    }

    // 0.13.0: past midnight, calc left open (or asleep), the notepad's
    // "today" moves on without a key pressed: the minute check says the day
    // changed, and main() has the notepad recalculate.
    void newDayRecalculatesTheNotepad() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        connect(t.data(), &RateTable::dayChanged, &pad, &Notepad::ratesChanged);
        QSignalSpy days(t.data(), &RateTable::dayChanged);
        const QDate day = RateTable::today();
        const auto sameDay = qScopeGuard([day] { RateTable::setToday(day); });
        pad.setText("today + 1 day");
        const QString before = pad.lines().at(0).toMap().value("result").toString();
        t->checkClock();
        QCOMPARE(days.count(), 0); // the same day: nothing
        RateTable::setToday(day.addDays(1));
        t->checkClock();
        const QString after = pad.lines().at(0).toMap().value("result").toString();
        t->checkClock();
        QCOMPARE(days.count(), 1); // once per new day, not at every check
        QVERIFY2(before.contains(QString::number(day.addDays(1).day())), qPrintable(before));
        QVERIFY2(after != before, qPrintable(after));
        QVERIFY2(after.contains(QString::number(day.addDays(2).day())), qPrintable(after));
    }

    // Review calc-2026-12-03-reaudit F-021: the converter's note under the
    // rates ("Outdated — …") follows midnight like the notepad's, also when
    // nothing is fetched and no rate changes.
    void newDayRenewsTheConvertersNote() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Converter converter(t.data());
        QCOMPARE(converter.ratesStatus(), QString());
        QSignalSpy renewed(&converter, &Converter::ratesChanged);
        const QDate day = RateTable::today();
        const auto sameDay = qScopeGuard([day] { RateTable::setToday(day); });
        RateTable::setToday(day.addDays(10));
        t->checkClock();
        QCOMPARE(renewed.count(), 1);
        QVERIFY2(converter.ratesStatus().startsWith("Outdated"), qPrintable(converter.ratesStatus()));
    }

    // A source that fails is asked again once an hour on the clock, not at
    // every minute check.
    void failedSourceWaitsForTheHour() {
        QTemporaryDir dir;
        const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-2);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", old, ecbRates()));
        writeFile(dir.filePath("rates-market.json"), marketJson("2026-11-12", old, marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                        QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(rates.offline());
        const QDateTime start = QDateTime::currentDateTimeUtc();
        const auto realTime = qScopeGuard([] { RateTable::setNow({}); });
        RateTable::setNow(start.addSecs(59 * 60));
        rates.checkClock();
        const bool tooEarly = rates.loading();
        RateTable::setNow(start.addSecs(61 * 60));
        rates.checkClock();
        const bool onTheHour = rates.loading();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(!tooEarly);
        QVERIFY(onTheHour);
    }

    // The clock set back is seen at the next minute check, also when it
    // still stands after the last hourly check (10:00 checked, 10:40 seen,
    // then 10:20): a check is due, not a wait until 11:00.
    void clockSetBackWithinTheHourIsACheckDue() {
        QTemporaryDir dir;
        const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-2);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-11", old, ecbRates()));
        writeFile(dir.filePath("rates-market.json"), marketJson("2026-11-12", old, marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                        QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(rates.offline());
        const QDateTime start = QDateTime::currentDateTimeUtc();
        const auto realTime = qScopeGuard([] { RateTable::setNow({}); });
        RateTable::setNow(start.addSecs(40 * 60));
        rates.checkClock();
        const bool withinTheHour = rates.loading();
        RateTable::setNow(start.addSecs(20 * 60));
        rates.checkClock();
        const bool afterGoingBack = rates.loading();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        // Once, not at every minute check from then on.
        RateTable::setNow(start.addSecs(21 * 60));
        rates.checkClock();
        const bool aMinuteLater = rates.loading();
        QVERIFY(!withinTheHour);
        QVERIFY(afterGoingBack);
        QVERIFY(!aMinuteLater);
    }

    // calc's main() checks for another calc before the table goes online.
    void startLaterStaysOffline() {
        QTemporaryDir dir;
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString(), RateTable::StartLater);
        Converter converter(&rates);
        converter.setCategory(Converter::Currency);
        rates.refreshIfStale();
        rates.refresh();
        QVERIFY(!rates.loading());
        rates.start();
        QVERIFY(rates.loading());
    }

    // The request carries nothing about the user: no system language.
    void requestCarriesNoLanguage() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray request;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &request] {
                request += socket->readAll();
                if (!request.contains("\r\n\r\n"))
                    return;
                socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir dir;
        const QUrl url(QStringLiteral("http://127.0.0.1:%1/rates").arg(server.serverPort()));
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        RateTable rates(dir.path(), url, QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY2(request.contains("User-Agent: calc\r\n"), request.constData());
        QVERIFY2(request.contains("Accept-Language: en\r\n"), request.constData());
        QVERIFY(!request.toLower().contains("cookie"));
    }

    // "sek" stays seconds; only "SEK" is the Swedish krona.
    void sekIsSeconds() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("30 sek in min\n2 min 30 sek in s");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("ok"));
        QVERIFY2(near(valueOf(pad.lines().at(0).toMap().value("result").toString()), 0.5),
                 qPrintable(pad.lines().at(0).toMap().value("result").toString()));
        QVERIFY(near(valueOf(pad.lines().at(1).toMap().value("result").toString()), 150));
    }

    // NPU-5: "SEK" in upper case is the Swedish krona, "sek" and "Sek."
    // stay seconds. NPDE-2: amounts of two currencies are not added.
    void sekInUpperCaseIsKrona() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.25}, {"SEK", 10}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), QJsonObject{{"afn", 80}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 SEK in EUR\n100 EUR in SEK\n100 SEK\n30 sek in min\n30 Sek. in min\n5 € 3 $\n5 € 50 Cent");
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        QCOMPARE(at(0).value("state").toString(), QString("ok"));
        QVERIFY2(near(valueOf(at(0).value("result").toString()), 10), qPrintable(at(0).value("result").toString()));
        QVERIFY2(at(0).value("result").toString().contains("€"), qPrintable(at(0).value("result").toString()));
        QVERIFY2(near(valueOf(at(1).value("result").toString()), 1000), qPrintable(at(1).value("result").toString()));
        QVERIFY2(at(1).value("result").toString().contains("SEK"), qPrintable(at(1).value("result").toString()));
        QCOMPARE(at(2).value("result").toString(), QString("100 SEK"));
        QCOMPARE(at(3).value("result").toString(), QString("0.5 min"));
        QCOMPARE(at(4).value("result").toString(), QString("0.5 min"));
        QCOMPARE(at(5).value("state").toString(), QString("error"));
        QVERIFY(at(5).value("result").toString().isEmpty());
        QCOMPARE(at(6).value("result").toString(), QString("5.50 €"));
    }

    // Review round 1, RFT-6: "SEK." in capitals at a sentence's end is never
    // seconds; "Sek." stays seconds. "Cent", "cents" and "ct" are euro
    // cents beside any currency but the dollar, where they are refused. SEN-10: "CUP" stays the peso. SDE-6: currency signs and codes before a number stay money.
    void readingsBesideCurrencies() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.25}, {"SEK", 10}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), QJsonObject{{"cup", 25}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("500 SEK.\n500 SEK. in EUR\n30 Sek. in min\n99 cents + 1 dollar\n1 $ + 50 ct\n50 Cent + 1 $\n"
                    "50 cents in euros\n50 cents + 1 €\n5 Euro 50 Cent\n1 € + 50 eurocent\n5 CUP\n$20\nEUR 20\n"
                    "100 SEK");
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        for (const int i : {0, 1}) {
            QVERIFY2(!at(i).value("result").toString().contains(" s") && !at(i).value("readAs").toString().contains("second"),
                     qPrintable(at(i).value("result").toString()));
            QVERIFY2(at(i).value("state").toString() == "error" || at(i).value("result").toString().contains("SEK")
                         || at(i).value("result").toString().contains("€"),
                     qPrintable(at(i).value("state").toString() + " " + at(i).value("result").toString()));
        }
        QCOMPARE(at(2).value("result").toString(), QString("0.5 min"));
        // Owner's decision: beside dollars calc does not know which cents;
        // everywhere else they are euro cents (QFT-9, KNP-8, KNP-9).
        auto refusedCents = [&](int i) {
            return at(i).value("state").toString() == "error" && at(i).value("result").toString().isEmpty()
                   && at(i).value("message").toString().startsWith("Cents next to a currency");
        };
        for (const int i : {3, 4, 5})
            QVERIFY2(refusedCents(i), qPrintable(at(i).value("result").toString() + at(i).value("message").toString()));
        QCOMPARE(at(6).value("result").toString(), QString("0.50 €"));
        QCOMPARE(at(7).value("result").toString(), QString("1.50 €"));
        QCOMPARE(at(8).value("result").toString(), QString("5.50 €"));
        QCOMPARE(at(9).value("result").toString(), QString("1.50 €"));
        QVERIFY2(at(10).value("result").toString().contains("CUP"), qPrintable(at(10).value("result").toString()));
        QCOMPARE(at(11).value("result").toString(), QString("20 $"));
        QCOMPARE(at(12).value("result").toString(), QString("20 €"));
        QCOMPARE(at(13).value("result").toString(), QString("100 SEK"));
        pad.setText("50 ct in USD\n2 € + 50 ct in $\n10 ct/kWh * 100 kWh in USD\nPreis = 5 $\nPreis + 50 ct\n"
                    "2 $ in ct\n1 US-Dollar + 5 ct\n5 $ 50 cents\n20 $ + 1 €\n5 $ 50\n5 $ 50 + 1 $\n2 CUP + 50 ct");
        // Line 4: the name holds dollars, so its cents are refused as well.
        for (const int i : {0, 1, 2, 4, 5, 6, 7})
            QVERIFY2(refusedCents(i), qPrintable(at(i).value("result").toString() + at(i).value("message").toString()));
        QCOMPARE(at(8).value("result").toString(), QString("17 €"));
        // "5 $ 50" stays refused: only the euro has that form.
        QCOMPARE(at(9).value("state").toString(), QString("error"));
        QCOMPARE(at(10).value("state").toString(), QString("error"));
        // Since 0.8.1 cents beside any currency but the euro are refused.
        QVERIFY(refusedCents(11));
    }

    // Owner's decision: cents beside dollars are refused, also when the
    // dollars stand behind a name of a line above. Without a dollar,
    // directly or through a name, cents stay euro cents.
    void centsNextToDollarsThroughNames() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.25}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        auto refusedCents = [&](int i) {
            return at(i).value("state").toString() == "error" && at(i).value("result").toString().isEmpty()
                   && at(i).value("message").toString().startsWith("Cents next to a currency");
        };
        pad.setText("Preis = 5 $\nPreis + 50 ct\nPreis + 50 cents\n50 Cent + Preis\nPreis in ct\nPreis - 5 ct\n"
                    "Doppelt = Preis * 2\nDoppelt + 50 ct\nLohn = 20 $/h\nLohn * 1 h + 50 ct\n"
                    "Preis * 2\nPreis + 1 $\nKaffee = 50 ct\nPreis + Kaffee");
        QCOMPARE(at(0).value("result").toString(), QString("5 $"));
        for (const int i : {1, 2, 3, 4, 5, 7, 9})
            QVERIFY2(refusedCents(i), qPrintable(QString::number(i) + ": " + at(i).value("result").toString()
                                                 + at(i).value("message").toString()));
        QCOMPARE(at(6).value("result").toString(), QString("10 $"));
        // Without cents typed in the line nothing changes.
        QCOMPARE(at(10).value("result").toString(), QString("10 $"));
        QCOMPARE(at(11).value("result").toString(), QString("6 $"));
        // Cents of a line without dollars are euro cents, also beside dollars.
        QCOMPARE(at(13).value("state").toString(), QString("ok"));
        // Without any dollar, typed or through a name, nothing changes.
        pad.setText("Preis = 5 €\nPreis + 50 ct\nUmgerechnet = 5 $ in €\nUmgerechnet + 50 ct");
        QCOMPARE(at(1).value("result").toString(), QString("5.50 €"));
        QCOMPARE(at(2).value("result").toString(), QString("4 €"));
        QCOMPARE(at(3).value("result").toString(), QString("4.50 €"));
    }

    // Review F-006: every dollar is a dollar. Cents beside a Canadian,
    // Australian, New Zealand, Hong Kong, Singapore or Taiwan dollar are
    // refused as beside the US dollar ("5 CAD + 50 ct" was 3.60 €), typed
    // or through a name; beside other currencies they stay euro cents.
    void centsNextToEveryDollar() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(),
                          QJsonObject{{"USD", 1.25}, {"CAD", 1.5}, {"AUD", 1.6}, {"NZD", 2}, {"HKD", 10},
                                      {"SGD", 1.5}, {"CHF", 0.8}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), QJsonObject{{"twd", 40}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        auto refusedCents = [&](int i) {
            return at(i).value("state").toString() == "error" && at(i).value("result").toString().isEmpty()
                   && at(i).value("message").toString().startsWith("Cents next to a currency");
        };
        pad.setText("5 CAD + 50 ct\n5 AUD + 50 cents\n5 NZD + 50 ct\n5 HKD + 50 ct\n5 SGD + 50 ct\n5 TWD + 50 ct\n"
                    "50 ct in CAD\n5 cad + 50 Cent\n2 € + 50 ct in AUD\nPreis = 5 CAD\nPreis + 50 ct\n"
                    "Lohn = 20 AUD/h\nLohn * 1 h + 50 ct\n5 CHF + 50 ct\n5 CAD + 1 €\n50 ct in €\nPreis * 2");
        for (const int i : {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12})
            QVERIFY2(refusedCents(i), qPrintable(QString::number(i) + ": " + at(i).value("result").toString()
                                                 + at(i).value("message").toString()));
        QCOMPARE(at(9).value("result").toString(), QString("5 CAD"));
        // Since 0.8.1 beside every other currency too; without cents
        // nothing changes.
        QVERIFY(refusedCents(13));
        QCOMPARE(at(14).value("result").toString(), QString("4.33 €"));
        QCOMPARE(at(15).value("result").toString(), QString("0.50 €"));
        QCOMPARE(at(16).value("result").toString(), QString("10 CAD"));
    }

    // The error names the currency without a rate, not "in".
    void missingRateNamesTheCurrency() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ecbJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.25}}));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), QJsonObject{{"btc", 0.00001}}));
        RateTable rates(dir.path(), QUrl::fromLocalFile(dir.filePath("x.json")),
                        QUrl::fromLocalFile(dir.filePath("y.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in Franken\n100 € in ZWL");
        QCOMPARE(pad.lines().at(0).toMap().value("message").toString(), QString("No exchange rate for “Franken”"));
        QVERIFY2(pad.lines().at(1).toMap().value("message").toString().contains("ZWL"),
                 qPrintable(pad.lines().at(1).toMap().value("message").toString()));
    }

    // Money is rounded commercially, and a small amount never shows as zero.
    void amountsRoundCommercially_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("shown");
        QTest::newRow("0.125 €") << "0.125 €" << "0.13 €";
        QTest::newRow("-0.125 €") << "-0.125 €" << "−0.13 €";
        QTest::newRow("0.135 €") << "0,135 € × 1" << "0.14 €";
        QTest::newRow("2.5 ¥") << "2.5 ¥" << "3 ¥";
    }

    void amountsRoundCommercially() {
        QFETCH(QString, input);
        QFETCH(QString, shown);
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText(input);
        QCOMPARE(pad.lines().constFirst().toMap().value("result").toString(), shown);
    }

    void smallAmountsKeepTheirDigits() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("0,001 € in $\n0,004 €");
        for (int i = 0; i < 2; ++i) {
            const QString result = pad.lines().at(i).toMap().value("result").toString();
            QVERIFY2(valueOf(result) > 0, qPrintable(result));
        }
    }

    // A rates date only where two currencies met.
    void noRatesDateWithoutConversion() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 USD\n100 $ + 19 %\n100 $ in €");
        QCOMPARE(pad.lines().at(0).toMap().value("rates").toString(), QString());
        QCOMPARE(pad.lines().at(1).toMap().value("rates").toString(), QString());
        QCOMPARE(pad.lines().at(2).toMap().value("ratesShort").toString(), QString("Nov 11"));
    }

    // Rates of another year show the year beside the result.
    void oldRatesShowTheYear() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), "2025-09-26", "2025-09-28"));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in $");
        QCOMPARE(pad.lines().constFirst().toMap().value("ratesShort").toString(), QString("Sep 26, 2025"));
    }

    // G69: a currency line is calculated in well under 5 ms. Measured as
    // the time the processor worked on it (all threads of the process:
    // libqalculate calculates in one of its own), not as time on the clock:
    // on a busy machine the clock counts the waiting for other programs
    // too, and the test failed there for no fault of calc's.
    void currencyLinesAreFast() {
        QTemporaryDir dir;
        QScopedPointer<RateTable> t(table(dir.path()));
        const QStringList lines = {"100 Euro in Dollar", "100 USD nach EUR", "1 Bitcoin in Euro", "100 AFN nach EUR",
                                   "20 £ in €", "5 € + 2,50 $", "2 × 50 USD in CHF", "1000 Yen in Euro"};
        const auto worked = [] {
            timespec now{};
            clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now);
            return now.tv_sec * 1e3 + now.tv_nsec / 1e6;
        };
        QList<double> times, onTheClock;
        for (int round = 0; round < 5; ++round) {
            for (const QString &line : lines) {
                Notepad pad(dir.filePath("settings.json"));
                QElapsedTimer timer;
                timer.start();
                const double before = worked();
                pad.setText(line);
                times << worked() - before;
                onTheClock << timer.nsecsElapsed() / 1e6;
                QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("ok"));
            }
        }
        std::sort(times.begin(), times.end());
        std::sort(onTheClock.begin(), onTheClock.end());
        const double median = times.at(times.size() / 2);
        qInfo("currency line: median %.3f ms of work (slowest %.3f ms), %.3f ms on the clock (slowest %.3f ms)", median,
              times.last(), onTheClock.at(onTheClock.size() / 2), onTheClock.last());
        QVERIFY2(median < 5.0, qPrintable(QString::number(median)));
    }

    // G161: "outdated" means three or more working days went by without
    // new rates. The ECB publishes on working days only, so a weekend, a
    // bank holiday beside one, or Easter never count.
    void outdatedCountsWorkingDays_data() {
        QTest::addColumn<QDate>("rates");
        QTest::addColumn<QDate>("today");
        QTest::addColumn<bool>("outdated");
        QTest::newRow("same day") << QDate(2026, 11, 26) << QDate(2026, 11, 26) << false;
        QTest::newRow("yesterday") << QDate(2026, 11, 25) << QDate(2026, 11, 26) << false;
        QTest::newRow("Friday's on Monday") << QDate(2026, 11, 20) << QDate(2026, 11, 23) << false;
        QTest::newRow("Friday's on Wednesday") << QDate(2026, 11, 20) << QDate(2026, 11, 25) << false;
        QTest::newRow("Friday's on Thursday") << QDate(2026, 11, 20) << QDate(2026, 11, 26) << true;
        // Easter 2026: Thursday's rates hold until Tuesday afternoon.
        QTest::newRow("Easter Tuesday") << QDate(2026, 4, 2) << QDate(2026, 4, 7) << false;
        QTest::newRow("after Easter week") << QDate(2026, 4, 2) << QDate(2026, 4, 9) << true;
        QTest::newRow("Monday's on Thursday") << QDate(2026, 11, 23) << QDate(2026, 11, 26) << false;
        QTest::newRow("Monday's on Friday") << QDate(2026, 11, 23) << QDate(2026, 11, 27) << true;
        QTest::newRow("weeks old") << QDate(2026, 10, 1) << QDate(2026, 11, 26) << true;
        QTest::newRow("a year old") << QDate(2025, 11, 26) << QDate(2026, 11, 26) << true;
        QTest::newRow("date ahead of the clock") << QDate(2026, 11, 28) << QDate(2026, 11, 26) << false;
        QTest::newRow("no date") << QDate() << QDate(2026, 11, 26) << false;
    }
    void outdatedCountsWorkingDays() {
        QFETCH(QDate, rates);
        QFETCH(QDate, today);
        QFETCH(bool, outdated);
        QCOMPARE(RateTable::outdated(rates, today), outdated);
    }

    // G161: fresh rates carry no note, the date stays where it was.
    void freshRatesCarryNoNote() {
        QTemporaryDir dir;
        const QString today = RateTable::today().toString(Qt::ISODate);
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), today, today));
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in $\n100 AFN in EUR\n100 €");
        for (int i = 0; i < 2; ++i) {
            const QVariantMap map = pad.lines().at(i).toMap();
            QCOMPARE(map.value("state").toString(), QString("ok"));
            QCOMPARE(map.value("ratesState").toString(), QString());
            QVERIFY(!map.value("ratesShort").toString().isEmpty());
        }
        QVERIFY(!pad.lines().at(2).toMap().contains("ratesState"));
    }

    // G161: rates nobody renewed for days say so beside every result that
    // used them; the result itself and the date stay.
    void oldRatesSayOutdated() {
        QTemporaryDir dir;
        const QDate old = RateTable::today().addDays(-10);
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), old.toString(Qt::ISODate),
                                          old.toString(Qt::ISODate)));
        QVERIFY(!t->offline());
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in $\n100 AFN in EUR\n100 DEM in EUR\n100 $ + 19 %");
        const QVariantMap ecb = pad.lines().at(0).toMap();
        QCOMPARE(ecb.value("state").toString(), QString("ok"));
        QCOMPARE(ecb.value("result").toString(), QString("125 $"));
        QCOMPARE(ecb.value("ratesState").toString(), QString("outdated"));
        const QLocale english(QLocale::English, QLocale::UnitedStates);
        QVERIFY(ecb.value("rates").toString().startsWith("ECB rates of " + english.toString(old, "MMM d")));
        QCOMPARE(pad.lines().at(1).toMap().value("ratesState").toString(), QString("outdated"));
        // A fixed euro rate never ages, and a line without a rate has no note.
        QCOMPARE(pad.lines().at(2).toMap().value("ratesState").toString(), QString());
        QVERIFY(!pad.lines().at(3).toMap().contains("ratesState"));
    }

    // G161: a source that could not be reached says "offline" beside the
    // results that used its rates, and only beside those.
    void unreachableSourceSaysOffline() {
        QTemporaryDir dir, server;
        const QString today = RateTable::today().toString(Qt::ISODate);
        // The market cache is two days old, so it is asked for and fails.
        writeFile(dir.filePath("rates.json"), ecbJson(today, QDateTime::currentDateTimeUtc(), ecbRates()));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson(today, QDateTime::currentDateTimeUtc().addDays(-2), marketRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("none.json")),
                        QUrl::fromLocalFile(server.filePath("none.json")), QString());
        Notepad pad(dir.filePath("settings.json"));
        connect(&rates, &RateTable::ratesChanged, &pad, &Notepad::ratesChanged);
        pad.setText("100 AFN in EUR\n100 € in $");
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(rates.offline("AFN"));
        QVERIFY(!rates.offline("USD"));
        // The notepad heard of it without being asked.
        QTRY_COMPARE(pad.lines().at(0).toMap().value("ratesState").toString(), QString("offline"));
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("ok"));
        QCOMPARE(pad.lines().at(1).toMap().value("ratesState").toString(), QString());
    }

    // F-005: a source that answers again with older rates (a cache on the
    // way) is reachable again, and the notepad hears of it too.
    void olderAnswerEndsOffline() {
        QTemporaryDir dir, server;
        const QString today = RateTable::today().toString(Qt::ISODate);
        writeFile(dir.filePath("rates.json"), ecbJson(today, QDateTime::currentDateTimeUtc(), ecbRates()));
        writeFile(dir.filePath("rates-market.json"),
                  marketJson(today, QDateTime::currentDateTimeUtc().addDays(-2), marketRates()));
        const QString market = server.filePath("market.json");
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("none.json")), QUrl::fromLocalFile(market),
                        QString());
        Notepad pad(dir.filePath("settings.json"));
        connect(&rates, &RateTable::ratesChanged, &pad, &Notepad::ratesChanged);
        pad.setText("100 AFN in EUR");
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(rates.offline("AFN"));
        QTRY_COMPARE(pad.lines().at(0).toMap().value("ratesState").toString(), QString("offline"));
        // The market answers again, with rates older than those in use.
        writeFile(market, marketJson(RateTable::today().addDays(-5).toString(Qt::ISODate), QDateTime(), marketRates()));
        rates.refreshIfStale();
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        QVERIFY(!rates.offline("AFN"));
        QTRY_COMPARE(pad.lines().at(0).toMap().value("ratesState").toString(), QString());
    }

    // G161: offline wins over outdated (it is the reason), and the rates
    // that ship with libqalculate count as offline too.
    void offlineWinsOverOutdated() {
        QTemporaryDir dir, server;
        const QDate old = RateTable::today().addDays(-30);
        writeFile(dir.filePath("rates.json"),
                  ecbJson(old.toString(Qt::ISODate), QDateTime::currentDateTimeUtc().addDays(-30), ecbRates()));
        RateTable rates(dir.path(), QUrl::fromLocalFile(server.filePath("none.json")),
                        QUrl::fromLocalFile(server.filePath("none.json")), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!rates.loading(), 5000);
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("100 € in $");
        QCOMPARE(pad.lines().constFirst().toMap().value("ratesState").toString(), QString("offline"));
    }

    // G161: the converter says the same about rates nobody renewed.
    void converterSaysOutdated() {
        QTemporaryDir dir;
        const QDate old = RateTable::today().addDays(-10);
        const QString fresh = RateTable::today().toString(Qt::ISODate);
        // The ECB's rates are a little older than the market's and still win.
        QScopedPointer<RateTable> t(table(dir.path(), QDateTime::currentDateTimeUtc(), old.toString(Qt::ISODate),
                                          old.addDays(1).toString(Qt::ISODate)));
        Converter converter(t.data());
        converter.setCategory(Converter::Currency);
        const QVariantList units = converter.units(Converter::Currency);
        auto indexOf = [&units](const QString &code) {
            for (int i = 0; i < units.size(); ++i)
                if (units.at(i).toMap().value("abbreviation") == code)
                    return i;
            return -1;
        };
        converter.setFromUnit(indexOf("EUR"));
        converter.setToUnit(indexOf("USD"));
        QCOMPARE(converter.ratesStatus(),
                 QString("Outdated — no newer rates since %1").arg(RateTable::englishDate(old)));
        // With today's rates there is nothing to say.
        QTemporaryDir freshDir;
        QScopedPointer<RateTable> today(table(freshDir.path(), QDateTime::currentDateTimeUtc(), fresh, fresh));
        Converter other(today.data());
        other.setCategory(Converter::Currency);
        other.setFromUnit(indexOf("EUR"));
        other.setToUnit(indexOf("USD"));
        QCOMPARE(other.ratesStatus(), QString());
    }

    // 0.17.0: at a start with the rates of the last one, the files for
    // libqalculate stay as they are; new rates are written.
    void sameRatesAreNotWrittenAgain() {
        QTemporaryDir dir;
        const auto inode = [&dir](const char *name) {
            struct stat info {};
            const QString path = dir.filePath(QStringLiteral("qalculate/") + QLatin1String(name));
            return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? qint64(info.st_ino) : qint64(-1);
        };
        const QDateTime now = QDateTime::currentDateTimeUtc();
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-13", now, {{"USD", 1.25}, {"CHF", 0.94}}));
        { RateTable table(dir.path(), {}, {}, {}, RateTable::StartLater); }
        const qint64 xml = inode("eurofxref-daily.xml"), json = inode("rates.json");
        QVERIFY(xml > 0);
        QVERIFY(json > 0);
        { RateTable table(dir.path(), {}, {}, {}, RateTable::StartLater); }
        QCOMPARE(inode("eurofxref-daily.xml"), xml);
        QCOMPARE(inode("rates.json"), json);
        writeFile(dir.filePath("rates.json"), ecbJson("2026-11-13", now, {{"USD", 1.5}, {"CHF", 0.94}}));
        RateTable table(dir.path(), {}, {}, {}, RateTable::StartLater);
        QFile file(dir.filePath("qalculate/rates.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("\"usd\": 1.5"));
        QCOMPARE(Qalc::instance().evaluate("3 USD to EUR").text, QString("2 €"));
    }
};

CALC_TEST(RateTests)
#include "test_rates.moc"
