#pragma once

#include <QDate>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

// The bridge to libqalculate, the calculation engine of Qalculate!, linked
// into calc. It evaluates the English expressions that FreeText produces
// from what the user typed into the Standard notepad, and refuses anything
// that libqalculate would turn into quiet nonsense: an error or warning while
// reading, a function or name left over in the result, a complex number, a
// sum of amounts that cannot be added ("5 € + 1", "20 °C + 10 °F"), the
// conversion of a value without a unit ("1000 in g"), or a conversion whose
// target unit is missing from the result.
//
// libqalculate keeps one global calculator; Qalc creates it on first use,
// loads only the definitions that ship with the library (never the user's
// own Qalculate! settings) and never fetches anything from the network.
// Exchange rates come from calc's RateTable, which writes libqalculate's
// rate files into a directory of calc's own (setRatesDir); libqalculate
// never reads ~/.local/share/qalculate and never downloads anything.
//
// Notepad names ("Miete = 850") become references: numbered variables named
// referenceName(i) that hold the exact value of a line, so later lines
// calculate with every digit and unit of it.
class Qalc {
public:
    struct Result {
        bool ok = false;
        // The result for the screen, digits grouped like calc's display
        // ("10,200", "11.02311310924388 lb").
        QString text;
        // Unitless real results only: the value with up to 32 significant
        // digits, no grouping ("0.33333333333333333333333333333333").
        QString number;
        // How libqalculate read the expression, in English with full unit
        // names ("5 kilograms → pounds").
        QString readAs;
        // Why there is no result ("Cannot divide by zero", "Invalid input",
        // "Cannot convert to m", "not understood").
        QString error;
        bool hasUnit = false;
        // An amount of money ("850 €"), not a price per unit.
        bool money = false;
        // The result has US dollars in it, as an amount or in a price per
        // unit ("5 $", "20 $/h").
        bool dollars = false;
        // An amount of time in one unit ("90 min", "1.5 h"), not a rate.
        bool time = false;
        // The currencies a rate was needed for ("USD"), and the date and
        // source of the oldest of their rates: ratesSource is "ECB",
        // "market" or "ECB, market". fixedRate: only old euro currencies
        // with their fixed conversion rates (DEM) took part.
        QStringList currencies;
        QDate ratesDate;
        QString ratesSource;
        bool fixedRate = false;
        // A source of one of those rates could not be reached the last time
        // (or only the rates that ship with libqalculate are there).
        bool ratesOffline = false;
    };

    struct RateInfo {
        QString source; // "ECB" or "market"
        QDate date;
        bool offline = false; // the source failed the last time, or never answered
    };

    static Qalc &instance();
    // Begins loading libqalculate's definitions (about 200 ms) in another
    // thread, for calc's start: the window is prepared meanwhile. From then
    // on instance() waits until they are loaded. To be called once, in the
    // main thread, before anything else of Qalc or FreeText.
    static void loadAhead();

    // Calculates one English expression. "to <unit>" at the end converts;
    // "to %" shows a value without a unit in percent ("0.25 to %" is
    // "25 %"). Never takes longer than TimeoutMs: everything libqalculate
    // does for the line (calculating, converting, printing) comes out of
    // it, and a line that does not finish in time is "Too complex", as is a
    // result too large or too small to print in time (beyond about
    // 1e±100000), decided by its size alone.
    Result evaluate(const QString &english);

    // True when two units as FreeText writes them ("kg", "g", "m^2") are of
    // one kind; for money, when both are the same currency (EUR, eurocent).
    bool sameKind(const QString &a, const QString &b);
    // How many of b make one a (kg, g -> 1000); 0 when they are not of one
    // kind. For money, only units of the same currency (EUR, eurocent).
    double unitRatio(const QString &a, const QString &b);
    // True when the square (degree 2) or cube (3) root of a unit as FreeText
    // writes it ("m^2", "L") is a plain unit again ("m", a length); false
    // for "m", "km/h" or a unit that is no amount of anything.
    bool rootIsPlain(const QString &unit, int degree);

    // The variable name of reference slot index, e.g. "zzcalcref3".
    static QString referenceName(int index);
    // Stores the value of the last successful evaluate() in a reference
    // slot, or empties the slot when the last one failed.
    void storeLastAs(int index);
    // Empties a slot: a later line that uses it is not understood.
    void clearReference(int index);
    // True when the name (lower case English, as FreeText produces it) is
    // a unit, function or constant libqalculate knows.
    bool knows(const QString &name) const;
    // How many names have what they were typed as remembered (one per
    // reference slot holding a result; for the tests).
    int typedFormsHeld() const;

    // The directory libqalculate reads its rate files from. Takes effect
    // when the calculator is created and with every loadRates().
    static void setRatesDir(const QString &dir);
    // Loads the rate files in dir; info says where each currency's rate
    // comes from. Currencies without an entry (and not fixed) are switched
    // off, so a stale built-in rate is never used.
    // Returns the codes now active (EUR, the fixed ones, and every
    // currency of info that libqalculate knows).
    QSet<QString> loadRates(const QString &dir, const QHash<QString, RateInfo> &info);
    // Counts the loadRates() calls: a result calculated before one may
    // differ after it.
    static int generation();
    // libqalculate's English name of a currency ("Afghan Afghani").
    QString currencyTitle(const QString &code) const;
    // The old euro currencies with fixed conversion rates (DEM, ATS, ...).
    static const QStringList &fixedEuroCurrencies();

    static constexpr int TimeoutMs = 300;
    // The time limit of one line, TimeoutMs unless a test sets another
    // (0: no time at all, every line runs out of it).
    static void setTimeLimit(int ms);
    static int currentTimeLimit();
    // The last evaluate() ran out of its time ("Too complex" by the clock,
    // not by the size of its numbers): it may succeed when tried again.
    bool lastOutOfTime() const;
    // While FreeText reads a line it asks unitRatio() and rootIsPlain(),
    // each with a time limit of its own. One that ran out of it says "no"
    // without knowing, so the line may be read as something else. It sets
    // this mark; whoever reads a line clears it first and takes nothing
    // from the reading when it is set afterwards.
    static void setReadingOutOfTime(bool out);
    static bool readingOutOfTime();

private:
    Qalc();
    struct Private;
    Private *d;
};
