#pragma once

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>

#include "real.h"

class QNetworkAccessManager;
class QNetworkReply;

// The one table of exchange rates that the Currency converter and the
// Standard notepad share, so both always calculate with the same numbers.
//
// Two sources, both "units per 1 EUR":
//   ECB     the ECB reference rates from api.frankfurter.dev (about 30
//           currencies); they win wherever both sources know a currency.
//   market  the rates libqalculate itself uses for all other currencies
//           (fawazahmed0/currency-api on cdn.jsdelivr.net, daily), limited
//           to the currencies libqalculate knows. Bitcoin comes from here
//           too, so neither Coinbase nor any other address is needed.
//
// Each answer is cached in the cache directory ($XDG_STATE_HOME/calc):
// rates.json (the ECB answer, the same file calc 0.4.0 wrote) and
// rates-market.json. Without a cache, the rates that ship with libqalculate
// (/usr/share/qalculate) stand in, with their own date. Each source is
// fetched at most once a day.
//
// After every change the table writes libqalculate's rate files into
// <cacheDir>/qalculate (calc's own directory, never ~/.local/share/qalculate)
// and has Qalc load them, then emits ratesChanged().
class RateTable : public QObject {
    Q_OBJECT

public:
    enum Source { Ecb, Market };
    // StartLater: no network and no timer until start() (calc's main()
    // first checks that no other calc runs).
    enum Start { StartNow, StartLater };

    struct Rate {
        QString code;   // "USD"
        Real perEuro;   // units of this currency per 1 EUR
        QString text;   // the same number as the source sent it ("1.1052")
        Source source = Ecb;
    };

    // An empty cacheDir means $XDG_STATE_HOME/calc; empty URLs mean the real
    // sources; bundledDir is where libqalculate's shipped rates live (tests
    // pass an empty string for "none"). Tests pass file:// URLs so they never
    // touch the network.
    explicit RateTable(const QString &cacheDir = {}, const QUrl &ecbUrl = {}, const QUrl &marketUrl = {},
                       const QString &bundledDir = QStringLiteral("/usr/share/qalculate"),
                       Start start = StartNow, QObject *parent = nullptr);
    ~RateTable() override;

    // EUR first, then every other currency in code order.
    const QVector<Rate> &rates() const { return m_rates; }
    // nullptr for a currency the table does not have.
    const Rate *find(const QString &code) const;

    QDate date(Source source) const { return source == Ecb ? m_ecb.date : m_market.date; }
    bool loading() const { return m_ecb.busy() || m_market.busy(); }
    // True when a fetch failed the last time, or when the table shows the
    // rates that ship with libqalculate because nothing was ever fetched.
    bool offline() const;
    // The same for the source of one currency (false for EUR and unknown codes).
    bool offline(const QString &code) const;
    // True when there are no rates at all besides EUR.
    bool empty() const { return m_rates.size() < 2; }

    QString cacheDir() const { return m_cacheDir; }
    // The directory libqalculate reads its rate files from.
    QString qalculateDir() const { return m_cacheDir + QStringLiteral("/qalculate"); }
    QUrl ecbUrl() const { return m_ecb.url; }
    QUrl marketUrl() const { return m_market.url; }

    // Starts fetching (now, then hourly checks); nothing before that.
    void start();
    // What the minute timer runs after start(): refreshIfStale() once a
    // whole hour has passed on the wall clock since the last check, or the
    // clock went back. A QTimer alone counts only the time the machine is
    // awake, so after a suspend the hourly check would come up to an hour
    // late (0.13.0). Also emits dayChanged() when the date moved on.
    // Public for the tests.
    void checkClock();
    // Fetches every source whose rates are missing or older than a day.
    void refreshIfStale();
    // Fetches both sources now (a source already being fetched is skipped).
    void refresh();

    // "Nov 13, 2026".
    static QString englishDate(const QDate &date);
    // True when rates of that date are older than they should be: three or
    // more working days (Monday to Friday) lie between the date and today.
    // The ECB publishes on working days only, in the afternoon, so rates
    // from Friday are the newest there are until Monday afternoon, and
    // Thursday's over Easter until Tuesday; none of that is "outdated".
    static bool outdated(const QDate &rates, const QDate &today = RateTable::today());
    // The day it is, for everything that judges the age of rates. The tests
    // fix it (setToday), so rates written into them with a date do not grow
    // old with the calendar; an invalid date means the real one again.
    static QDate today();
    static void setToday(const QDate &day);
    // The time it is (UTC), for the age of downloads and the hourly check;
    // the tests fix it (setNow) to stand for a suspend. Invalid: real time.
    static QDateTime now();
    static void setNow(const QDateTime &time);
    // The longest a download may take in all (audit R04), however slowly
    // its bytes keep coming; the tests shorten it. A negative value: the
    // default, a minute.
    static void setTotalTimeout(int milliseconds);

signals:
    void ratesChanged();
    // loading() or offline() changed.
    void statusChanged();
    // today() is another day than at the last minute check: whatever
    // counts from today (the notepad's "today", "outdated" rates) is due
    // again, also when calc was asleep over midnight (0.13.0).
    void dayChanged();

private:
    struct Feed {
        QUrl url;
        QString cacheName;
        bool ecb = false; // which of the two answers it reads
        QDate date;
        QDateTime fetchedAt; // invalid: never fetched (bundled or nothing)
        bool bundled = false;
        bool failed = false;
        QHash<QString, QString> rates; // code -> number as sent
        QNetworkReply *reply = nullptr;
        // The request goes out as soon as the certificates are read (Tls).
        bool waiting = false;
        bool busy() const { return reply || waiting; }
    };

    bool parseEcb(const QByteArray &json, Feed &feed) const;
    bool parseMarket(const QByteArray &json, Feed &feed) const;
    bool parseBundledEcb(const QByteArray &xml, Feed &feed) const;
    bool parse(Feed &feed, const QByteArray &data) const;
    // A downloaded answer: a date not in the future, enough currencies
    // (previousCount: how many the source has now).
    bool plausible(const Feed &feed, int previousCount) const;
    void loadCache(Feed &feed);
    void loadBundled(Feed &feed, const QString &file);
    bool stale(const Feed &feed) const;
    void fetch(Feed &feed);
    void onReply(Feed &feed, QNetworkReply *reply);
    // Merges both feeds, writes libqalculate's files and loads them.
    void rebuild();
    void writeQalculateFiles() const;

    QString m_cacheDir;
    QString m_bundledDir;
    Feed m_ecb;
    Feed m_market;
    QVector<Rate> m_rates;
    QNetworkAccessManager *m_network = nullptr;
    bool m_started = false;
    QDateTime m_lastCheck; // wall clock of the last hourly check
    QDateTime m_lastSeen;  // wall clock at the last minute check
    QDate m_day;           // today() at the last minute check
};
