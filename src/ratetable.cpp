#include "ratetable.h"

#include "qalc.h"
#include "tls.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace {

// The ECB reference rates, the same address calc 0.4.0 used.
const char *const DefaultEcbUrl = "https://api.frankfurter.dev/v1/latest?base=EUR";
// libqalculate's own source for every other currency (its source no. 3).
const char *const DefaultMarketUrl = "https://cdn.jsdelivr.net/npm/@fawazahmed0/currency-api@latest/v1/currencies/eur.json";

// Windows refreshes currency data once a day (CurrencyDataLoader DayDuration).
constexpr qint64 MaxAgeSeconds = 24 * 60 * 60;
// Big enough for a slow connection, short enough that "Updating…" never
// hangs around forever when the network silently drops packets.
constexpr int TimeoutMs = 15000;
// The transfer timeout above only counts silence: a source that sends a
// byte now and then would keep "Updating…" forever. A download ends after
// this long in all (audit R04).
constexpr int TotalTimeoutMs = 60 * 1000;
// A long-running calc still gets the next day's rates: checked hourly on
// the wall clock, looked at once a minute (cheap: two times compared).
constexpr qint64 CheckIntervalSeconds = 60 * 60;
constexpr int ClockTickMs = 60 * 1000;

// Far more than either answer needs (the market list is about 50 kB).
constexpr qint64 MaxAnswerBytes = 4 * 1024 * 1024;
// A real answer has about 30 (ECB) and several hundred (market) rates. An
// answer with fewer than this, or than half the rates in use, is broken or
// foreign and changes nothing.
constexpr int MinEcbRates = 20;
constexpr int MinMarketRates = 100;
// How many days the ECB rates may be older than the market's and still win.
constexpr qint64 EcbGraceDays = 4;
// Working days without new rates before they are called outdated.
constexpr qint64 OutdatedWorkingDays = 3;
// Rates outside this range are no currency per euro.
constexpr double MinRate = 1e-9;
constexpr double MaxRate = 1e12;

// A decimal in plain notation: "2e+07" → "20000000", "2e-05" → "0.00002".
// libqalculate reads its rate files only in plain notation.
QString plainDecimal(const QString &number) {
    const int e = number.indexOf(QLatin1Char('e'), 0, Qt::CaseInsensitive);
    if (e < 0)
        return number;
    QString mantissa = number.left(e);
    const int exponent = number.mid(e + 1).toInt();
    const bool negative = mantissa.startsWith(QLatin1Char('-'));
    if (negative)
        mantissa.remove(0, 1);
    int point = mantissa.indexOf(QLatin1Char('.'));
    if (point < 0)
        point = mantissa.size();
    QString digits = mantissa;
    digits.remove(QLatin1Char('.'));
    point += exponent;
    if (point <= 0) {
        digits = QStringLiteral("0.") + QString(-point, QLatin1Char('0')) + digits;
    } else if (point >= digits.size()) {
        digits += QString(point - digits.size(), QLatin1Char('0'));
    } else {
        digits.insert(point, QLatin1Char('.'));
    }
    // No leading zeros except the one before the point.
    while (digits.size() > 1 && digits.startsWith(QLatin1Char('0')) && digits.at(1) != QLatin1Char('.'))
        digits.remove(0, 1);
    return negative ? QLatin1Char('-') + digits : digits;
}

// A rate as calc keeps it: the shortest text that reads back as the double
// the JSON held, which is the decimal the source sent ("1.1052"), in plain
// notation.
bool rateText(const QJsonValue &value, QString &text) {
    if (!value.isDouble())
        return false;
    const double rate = value.toDouble();
    if (!std::isfinite(rate) || rate < MinRate || rate > MaxRate)
        return false;
    text = plainDecimal(QString::number(rate, 'g', QLocale::FloatingPointShortest));
    return true;
}

bool isCode(const QString &code) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Z]{3}$"));
    return pattern.match(code).hasMatch();
}

QString stateDir() {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/calc");
}

} // namespace

QString RateTable::englishDate(const QDate &date) {
    return QLocale(QLocale::English, QLocale::UnitedStates).toString(date, QStringLiteral("MMM d, yyyy"));
}

namespace {
QDate &fixedToday() {
    static QDate day;
    return day;
}
} // namespace

QDate RateTable::today() {
    if (fixedToday().isValid())
        return fixedToday();
    // Asked for every line of the notepad: looked up in the time zone once a
    // second at most.
    static time_t second = -1;
    static QDate day;
    if (const time_t now = time(nullptr); now != second) {
        day = QDate::currentDate();
        second = now;
    }
    return day;
}

void RateTable::setToday(const QDate &day) {
    fixedToday() = day;
}

namespace {
QDateTime &fixedNow() {
    static QDateTime time;
    return time;
}
} // namespace

QDateTime RateTable::now() {
    return fixedNow().isValid() ? fixedNow() : QDateTime::currentDateTimeUtc();
}

void RateTable::setNow(const QDateTime &time) {
    fixedNow() = time.isValid() ? time.toUTC() : QDateTime();
}

namespace {
int &totalTimeout() {
    static int milliseconds = TotalTimeoutMs;
    return milliseconds;
}
} // namespace

void RateTable::setTotalTimeout(int milliseconds) {
    totalTimeout() = milliseconds < 0 ? TotalTimeoutMs : milliseconds;
}

bool RateTable::outdated(const QDate &rates, const QDate &today) {
    if (!rates.isValid() || !today.isValid() || rates >= today)
        return false;
    // Whole weeks first, so rates of years ago cost nothing.
    const qint64 between = rates.daysTo(today) - 1; // the days strictly between the two
    qint64 working = between / 7 * 5;
    QDate day = rates.addDays(1 + between / 7 * 7);
    for (; day < today && working < OutdatedWorkingDays; day = day.addDays(1))
        working += day.dayOfWeek() <= 5 ? 1 : 0;
    return working >= OutdatedWorkingDays;
}

RateTable::RateTable(const QString &cacheDir, const QUrl &ecbUrl, const QUrl &marketUrl, const QString &bundledDir,
                     Start start, QObject *parent)
    : QObject(parent), m_cacheDir(cacheDir.isEmpty() ? stateDir() : cacheDir), m_bundledDir(bundledDir) {
    m_ecb.url = ecbUrl.isEmpty() ? QUrl(QString::fromLatin1(DefaultEcbUrl)) : ecbUrl;
    m_ecb.cacheName = QStringLiteral("rates.json");
    m_ecb.ecb = true;
    m_market.url = marketUrl.isEmpty() ? QUrl(QString::fromLatin1(DefaultMarketUrl)) : marketUrl;
    m_market.cacheName = QStringLiteral("rates-market.json");

    loadCache(m_ecb);
    loadCache(m_market);
    if (!m_bundledDir.isEmpty()) {
        if (m_ecb.rates.isEmpty())
            loadBundled(m_ecb, QStringLiteral("eurofxref-daily.xml"));
        if (m_market.rates.isEmpty())
            loadBundled(m_market, QStringLiteral("rates.json"));
    }
    rebuild();

    if (start == StartNow)
        this->start();
}

RateTable::~RateTable() {
    // Aborting emits finished(); nothing of this object may run by then.
    for (Feed *feed : {&m_ecb, &m_market}) {
        if (feed->reply) {
            feed->reply->disconnect(this);
            feed->reply->abort();
            feed->reply->deleteLater();
            feed->reply = nullptr;
        }
    }
}

const RateTable::Rate *RateTable::find(const QString &code) const {
    for (const Rate &rate : m_rates)
        if (rate.code == code)
            return &rate;
    return nullptr;
}

bool RateTable::offline() const {
    if (empty())
        return false;
    // A source that has rates but never fetched them shows libqalculate's
    // shipped ones; a source without any rates is not shown at all.
    for (const Feed *feed : {&m_ecb, &m_market})
        if (feed->failed || (!feed->rates.isEmpty() && feed->bundled))
            return true;
    return false;
}

bool RateTable::offline(const QString &code) const {
    const Rate *rate = find(code);
    if (!rate || code == QLatin1String("EUR"))
        return false;
    const Feed &feed = rate->source == Ecb ? m_ecb : m_market;
    return feed.failed || feed.bundled;
}

// ---- Reading ----

bool RateTable::parseEcb(const QByteArray &json, Feed &feed) const {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("base")).toString() != QLatin1String("EUR"))
        return false;
    const QDate date = QDate::fromString(root.value(QStringLiteral("date")).toString(), Qt::ISODate);
    const QJsonObject rates = root.value(QStringLiteral("rates")).toObject();
    if (!date.isValid() || rates.isEmpty())
        return false;
    QHash<QString, QString> parsed;
    for (auto it = rates.constBegin(); it != rates.constEnd(); ++it) {
        if (!isCode(it.key()) || it.key() == QLatin1String("EUR"))
            continue;
        QString text;
        if (!rateText(it.value(), text))
            return false; // a broken answer changes nothing
        parsed.insert(it.key(), text);
    }
    if (parsed.isEmpty())
        return false;
    feed.rates = parsed;
    feed.date = date;
    feed.fetchedAt = QDateTime::fromString(root.value(QStringLiteral("fetched")).toString(), Qt::ISODate);
    return true;
}

bool RateTable::parseMarket(const QByteArray &json, Feed &feed) const {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject root = doc.object();
    const QDate date = QDate::fromString(root.value(QStringLiteral("date")).toString(), Qt::ISODate);
    const QJsonObject rates = root.value(QStringLiteral("eur")).toObject();
    if (!date.isValid() || rates.isEmpty())
        return false;
    QHash<QString, QString> parsed;
    for (auto it = rates.constBegin(); it != rates.constEnd(); ++it) {
        const QString code = it.key().toUpper();
        // Tokens with longer names ("1inch") are not currencies libqalculate
        // knows; zero or missing values are skipped, not fatal: the market
        // list carries hundreds of entries of mixed quality.
        if (!isCode(code) || code == QLatin1String("EUR"))
            continue;
        QString text;
        if (rateText(it.value(), text))
            parsed.insert(code, text);
    }
    if (parsed.isEmpty())
        return false;
    feed.rates = parsed;
    feed.date = date;
    feed.fetchedAt = QDateTime::fromString(root.value(QStringLiteral("fetched")).toString(), Qt::ISODate);
    return true;
}

bool RateTable::parseBundledEcb(const QByteArray &xml, Feed &feed) const {
    const QString text = QString::fromUtf8(xml);
    static const QRegularExpression time(QStringLiteral("time=['\"](\\d{4}-\\d{2}-\\d{2})['\"]"));
    static const QRegularExpression cube(QStringLiteral("currency=['\"]([A-Z]{3})['\"]\\s+rate=['\"]([0-9.eE+-]+)['\"]"));
    const QDate date = QDate::fromString(time.match(text).captured(1), Qt::ISODate);
    if (!date.isValid())
        return false;
    QHash<QString, QString> parsed;
    for (auto it = cube.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        bool ok = false;
        const double rate = m.captured(2).toDouble(&ok);
        if (ok && std::isfinite(rate) && rate >= MinRate && rate <= MaxRate)
            parsed.insert(m.captured(1), plainDecimal(m.captured(2)));
    }
    if (parsed.isEmpty())
        return false;
    feed.rates = parsed;
    feed.date = date;
    feed.fetchedAt = {};
    return true;
}

bool RateTable::parse(Feed &feed, const QByteArray &data) const {
    return feed.ecb ? parseEcb(data, feed) : parseMarket(data, feed);
}

bool RateTable::plausible(const Feed &feed, int previousCount) const {
    // Rates are published for a day that has begun somewhere on earth.
    if (!feed.date.isValid() || feed.date > now().date().addDays(1))
        return false;
    const int minimum = std::min<int>(feed.ecb ? MinEcbRates : MinMarketRates, (previousCount + 1) / 2);
    return feed.rates.size() >= minimum;
}

void RateTable::loadCache(Feed &feed) {
    QFile file(m_cacheDir + QLatin1Char('/') + feed.cacheName);
    if (!file.open(QIODevice::ReadOnly))
        return;
    Feed loaded = feed;
    if (!parse(loaded, file.readAll()))
        return;
    // Older cache files without a "fetched" stamp age by their file time.
    if (!loaded.fetchedAt.isValid())
        loaded.fetchedAt = QFileInfo(file).lastModified().toUTC();
    feed.rates = loaded.rates;
    feed.date = loaded.date;
    feed.fetchedAt = loaded.fetchedAt;
    feed.bundled = false;
}

void RateTable::loadBundled(Feed &feed, const QString &name) {
    QFile file(m_bundledDir + QLatin1Char('/') + name);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray data = file.readAll();
    Feed loaded = feed;
    const bool ok = feed.ecb ? parseBundledEcb(data, loaded) : parseMarket(data, loaded);
    if (!ok)
        return;
    feed.rates = loaded.rates;
    feed.date = loaded.date;
    feed.fetchedAt = {};
    feed.bundled = true;
}

// ---- Fetching ----

bool RateTable::stale(const Feed &feed) const {
    // A download time in the future (the clock was wrong) counts as old, or
    // the rates would never be fetched again.
    const qint64 age = feed.fetchedAt.isValid() ? feed.fetchedAt.secsTo(now()) : -1;
    return feed.rates.isEmpty() || age < -300 || !feed.fetchedAt.isValid() || age > MaxAgeSeconds;
}

void RateTable::start() {
    if (m_started)
        return;
    m_started = true;
    auto *timer = new QTimer(this);
    timer->setInterval(ClockTickMs);
    connect(timer, &QTimer::timeout, this, &RateTable::checkClock);
    timer->start();
    m_lastCheck = now();
    m_lastSeen = m_lastCheck;
    m_day = today();
    refreshIfStale();
}

void RateTable::checkClock() {
    if (!m_started)
        return;
    if (today() != m_day) {
        m_day = today();
        emit dayChanged();
    }
    const QDateTime time = now();
    // Set back: earlier than at the minute check before, which is not the
    // same as earlier than the last hourly check (10:00 checked, 10:40
    // seen, then 10:20).
    const bool wentBack = m_lastSeen.isValid() && m_lastSeen.secsTo(time) < 0;
    m_lastSeen = time;
    const qint64 passed = m_lastCheck.secsTo(time);
    if (!wentBack && passed >= 0 && passed < CheckIntervalSeconds)
        return;
    m_lastCheck = time;
    refreshIfStale();
}

void RateTable::refreshIfStale() {
    if (!m_started)
        return;
    // A source that failed is asked again by the hourly check (on the
    // wall clock, see checkClock) or when Currency is opened, never in a loop;
    // also when its rates are not old yet (a fetch asked for by hand that
    // failed, audit R19), or it would say "offline" for up to a day.
    bool taken = false;
    for (Feed *feed : {&m_ecb, &m_market}) {
        if (feed->busy() || (!stale(*feed) && !feed->failed))
            continue;
        // calc and its further windows share the cache: rates another
        // window fetched meanwhile are taken, not fetched again (release
        // audit F-022). Not rates of an earlier day than those in use (an
        // answer late on its way), which onReply would not take either.
        Feed cached = *feed;
        loadCache(cached);
        const bool notOlder = feed->bundled || !feed->date.isValid() || cached.date >= feed->date;
        if (!stale(cached) && notOlder && (!feed->fetchedAt.isValid() || cached.fetchedAt > feed->fetchedAt)) {
            feed->rates = cached.rates;
            feed->date = cached.date;
            feed->fetchedAt = cached.fetchedAt;
            feed->bundled = false;
            feed->failed = false;
            taken = true;
            continue;
        }
        fetch(*feed);
    }
    if (taken) {
        rebuild();
        emit statusChanged();
    }
}

void RateTable::refresh() {
    if (!m_started)
        return;
    for (Feed *feed : {&m_ecb, &m_market})
        if (!feed->busy())
            fetch(*feed);
}

void RateTable::fetch(Feed &feed) {
    if (!Tls::ready(feed.url)) {
        feed.waiting = true;
        Tls::whenReady(this, [this, &feed] {
            feed.waiting = false;
            fetch(feed);
        });
        emit statusChanged();
        return;
    }
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
        // No address other than the two sources: a redirect elsewhere fails.
        m_network->setRedirectPolicy(QNetworkRequest::SameOriginRedirectPolicy);
    }
    QNetworkRequest request(feed.url);
    request.setTransferTimeout(TimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("calc"));
    // The same for everyone: Qt would otherwise send the system language.
    request.setRawHeader("Accept-Language", "en");
    // Nothing that could recognise calc again: no cookies in, none kept.
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    feed.reply = m_network->get(request);
    QNetworkReply *reply = feed.reply;
    // An endless or huge answer is cut off; it then counts as broken.
    connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 received, qint64 total) {
        if (received > MaxAnswerBytes || total > MaxAnswerBytes)
            reply->abort();
    });
    // Aborted, it counts as broken like any other failed answer.
    QTimer::singleShot(totalTimeout(), reply, [reply] {
        if (reply->isRunning())
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, &feed, reply]() { onReply(feed, reply); });
    emit statusChanged();
}

void RateTable::onReply(Feed &feed, QNetworkReply *reply) {
    reply->deleteLater();
    if (reply != feed.reply)
        return;
    feed.reply = nullptr;
    const QByteArray data = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
    Feed loaded = feed;
    // A broken, foreign or implausible answer changes nothing and is not kept.
    const bool ok = !data.isEmpty() && data.size() <= MaxAnswerBytes && parse(loaded, data) && plausible(loaded, int(feed.rates.size()));
    // An answer older than the rates in use (a cache on the way) is no news:
    // the rates stay, and the source counts as asked for today.
    const bool older = ok && !feed.bundled && feed.date.isValid() && loaded.date < feed.date;
    if (qEnvironmentVariableIsSet("CALC_DEBUG_RATES"))
        qInfo("calc: rates from %s: %s", qPrintable(feed.url.host()),
              older ? "older than the cache"
              : ok  ? "ok"
                    : qPrintable(reply->errorString().isEmpty() ? QStringLiteral("unreadable") : reply->errorString()));
    const bool wasFailed = feed.failed;
    feed.failed = !ok;
    if (older) {
        feed.fetchedAt = now();
        // The source answers again: the notepad stops saying "offline".
        if (wasFailed && !feed.rates.isEmpty())
            rebuild();
    } else if (ok) {
        feed.rates = loaded.rates;
        feed.date = loaded.date;
        feed.fetchedAt = now();
        feed.bundled = false;
        // What was received plus the download time, atomically, so a crash
        // mid-write never leaves a broken cache behind.
        QJsonObject root = QJsonDocument::fromJson(data).object();
        root.insert(QStringLiteral("fetched"), feed.fetchedAt.toString(Qt::ISODate));
        QDir().mkpath(m_cacheDir);
        QSaveFile file(m_cacheDir + QLatin1Char('/') + feed.cacheName);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
            file.commit();
        }
        rebuild();
    } else if (wasFailed != feed.failed && !feed.rates.isEmpty()) {
        // The same rates, but whether their source can be reached changed:
        // the notepad says "offline" beside the results that use them.
        rebuild();
    }
    emit statusChanged();
}

// ---- The merged table ----

void RateTable::rebuild() {
    // libqalculate must read calc's directory before it is first created.
    Qalc::setRatesDir(qalculateDir());
    Qalc &qalc = Qalc::instance();
    const QStringList &fixed = Qalc::fixedEuroCurrencies();

    QVector<Rate> list;
    list.append({QStringLiteral("EUR"), Real(1), QStringLiteral("1"), Ecb});
    auto add = [&](const QString &code, const QString &text, Source source) {
        bool ok = false;
        const Real value = Real::parse(text, &ok);
        if (ok && value > Real(0))
            list.append({code, value, text, source});
    };
    // The ECB wins where both know a currency, unless its rates are much
    // older than the market's (the ECB publishes on working days only, so a
    // few days are normal; weeks mean its source failed for a long time).
    const bool ecbWins = !m_market.date.isValid() || !m_ecb.date.isValid()
                         || m_ecb.date.daysTo(m_market.date) <= EcbGraceDays;
    for (auto it = m_ecb.rates.constBegin(); it != m_ecb.rates.constEnd(); ++it)
        if (!fixed.contains(it.key()) && (ecbWins || !m_market.rates.contains(it.key())))
            add(it.key(), it.value(), Ecb);
    for (auto it = m_market.rates.constBegin(); it != m_market.rates.constEnd(); ++it) {
        // The fixed old euro currencies keep libqalculate's exact
        // conversion rates.
        if ((ecbWins && m_ecb.rates.contains(it.key())) || fixed.contains(it.key()))
            continue;
        add(it.key(), it.value(), Market);
    }
    std::sort(list.begin() + 1, list.end(), [](const Rate &a, const Rate &b) { return a.code < b.code; });
    m_rates = list;

    writeQalculateFiles();
    QHash<QString, Qalc::RateInfo> info;
    for (const Rate &rate : std::as_const(m_rates)) {
        if (rate.code == QLatin1String("EUR"))
            continue;
        const Feed &feed = rate.source == Ecb ? m_ecb : m_market;
        info.insert(rate.code, {rate.source == Ecb ? QStringLiteral("ECB") : QStringLiteral("market"),
                                date(rate.source), feed.failed || feed.bundled});
    }
    // Currencies libqalculate does not know would be unknown words in the
    // notepad, so the table keeps only those it took on.
    const QSet<QString> active = qalc.loadRates(qalculateDir(), info);
    m_rates.erase(std::remove_if(m_rates.begin(), m_rates.end(),
                                 [&active](const Rate &rate) { return !active.contains(rate.code); }),
                  m_rates.end());
    emit ratesChanged();
}

void RateTable::writeQalculateFiles() const {
    // Both files libqalculate reads carry every rate of the table, with the
    // same numbers, so it does not matter which one libqalculate prefers.
    const QString dir = qalculateDir();
    QDir().mkpath(dir);
    const QDate newest = std::max(m_ecb.date, m_market.date);
    const QString day = (newest.isValid() ? newest : QDate::currentDate()).toString(Qt::ISODate);

    QString xml = QStringLiteral(
                      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      "<gesmes:Envelope xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
                      "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\">\n"
                      "\t<gesmes:subject>Reference rates</gesmes:subject>\n"
                      "\t<Cube>\n\t\t<Cube time='%1'>\n")
                      .arg(day);
    QString json = QStringLiteral("{\n\t\"date\": \"%1\",\n\t\"eur\": {\n").arg(day);
    QStringList entries;
    for (const Rate &rate : m_rates) {
        if (rate.code == QLatin1String("EUR"))
            continue;
        xml += QStringLiteral("\t\t\t<Cube currency='%1' rate='%2'/>\n").arg(rate.code, rate.text);
        entries << QStringLiteral("\t\t\"%1\": %2").arg(rate.code.toLower(), rate.text);
    }
    xml += QStringLiteral("\t\t</Cube>\n\t</Cube>\n</gesmes:Envelope>\n");
    json += entries.join(QStringLiteral(",\n")) + QStringLiteral("\n\t}\n}\n");

    // Written only when something changed: this runs at every start, and
    // each file written is synced to the disk while the window waits.
    auto write = [&dir](const QString &name, const QString &content) {
        const QString path = dir + QLatin1Char('/') + name;
        const QByteArray data = content.toUtf8();
        QFile there(path);
        if (there.open(QIODevice::ReadOnly) && there.readAll() == data)
            return;
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(data);
            file.commit();
        }
    };
    write(QStringLiteral("eurofxref-daily.xml"), xml);
    write(QStringLiteral("rates.json"), json);
    // libqalculate takes Bitcoin from Coinbase's answer only (EUR per BTC);
    // calc writes it from the market rate instead of asking Coinbase.
    if (const Rate *btc = find(QStringLiteral("BTC"))) {
        const QString amount = (Real(1) / btc->perEuro).toString(30);
        write(QStringLiteral("btc.json"),
              QStringLiteral("{\"data\":{\"base\":\"BTC\",\"currency\":\"EUR\",\"amount\":\"%1\"}}").arg(amount));
    } else {
        QFile::remove(dir + QStringLiteral("/btc.json"));
    }
    // libqalculate's Belarus source is not used; BYN comes from rates.json.
    QFile::remove(dir + QStringLiteral("/nrby.json"));
}
