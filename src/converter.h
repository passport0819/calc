#pragma once

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVector>

#include "real.h"

class RateTable;

// The unit converter of the Windows 11 Calculator: 13 categories (Currency
// first, then Volume … Angle in Windows order), two fields that each show a
// value in a unit, and a keypad that types into the active field while the
// other field shows the conversion.
//
// Units are addressed by their index in units(category); fromUnit is the unit
// of the top field and toUnit the unit of the bottom field, whichever of the
// two is active. Conversion factors are exact decimal strings parsed into Real,
// so 1 in shows exactly 2.54 cm and 180 deg shows π rad to 16 digits.
//
// Currency rates come from calc's RateTable, shared with the Standard
// notepad: the ECB reference rates plus the market rates libqalculate uses
// for all other currencies. EUR is always available; the other currencies
// appear once rates are known. Old currencies ("(obsolete)") are not listed.
class Converter : public QObject {
    Q_OBJECT
    // Category names in Windows order ("Currency", "Volume", …, "Angle").
    Q_PROPERTY(QStringList categories READ categories CONSTANT)
    Q_PROPERTY(int category READ category WRITE setCategory NOTIFY categoryChanged)
    // The units of the current category: [{name, abbreviation}], the same as
    // units(category). Changes with the category and when currency rates load.
    Q_PROPERTY(QVariantList currentUnits READ currentUnits NOTIFY unitsChanged)
    // Index into currentUnits of the top field's unit.
    Q_PROPERTY(int fromUnit READ fromUnit WRITE setFromUnit NOTIFY fromUnitChanged)
    // Index into currentUnits of the bottom field's unit.
    Q_PROPERTY(int toUnit READ toUnit WRITE setToUnit NOTIFY toUnitChanged)
    // Display text of the top and bottom field, with digit grouping.
    Q_PROPERTY(QString fromValue READ fromValue NOTIFY fromValueChanged)
    Q_PROPERTY(QString toValue READ toValue NOTIFY toValueChanged)
    // 0 = top field, 1 = bottom field; the keypad types into this one.
    Q_PROPERTY(int activeField READ activeField WRITE setActiveField NOTIFY activeFieldChanged)
    // Up to three "About equal to" texts like "0.08 ft" or "0.03 jumbo jets".
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY suggestionsChanged)
    // Keypad commands that do nothing right now ("negate" outside Temperature,
    // "." for currencies without minor units such as JPY); QML greys them.
    Q_PROPERTY(QStringList disabledCommands READ disabledCommands NOTIFY disabledCommandsChanged)
    Q_PROPERTY(bool negateEnabled READ negateEnabled NOTIFY categoryChanged)
    Q_PROPERTY(bool isCurrency READ isCurrency NOTIFY categoryChanged)
    // "Updated Nov 11, 2026" (from the ECB date), or empty without rates.
    Q_PROPERTY(QString ratesDate READ ratesDate NOTIFY ratesChanged)
    // "" when all is well, "Updating…", "Offline — showing rates from Nov 11, 2026"
    // or "No exchange rates yet — check the connection".
    Q_PROPERTY(QString ratesStatus READ ratesStatus NOTIFY ratesChanged)
    Q_PROPERTY(bool ratesLoading READ ratesLoading NOTIFY ratesChanged)
    // Windows's rate line under the currency fields, from the active field's
    // currency to the other one: "1 EUR = 1.08 USD"; empty outside Currency.
    Q_PROPERTY(QString currencyRatio READ currencyRatio NOTIFY currencyRatioChanged)

public:
    enum Category {
        Currency,
        Volume,
        Length,
        Weight,
        Temperature,
        Energy,
        Area,
        Speed,
        Time,
        Power,
        Data,
        Pressure,
        Angle,
        CategoryCount
    };
    Q_ENUM(Category)

    // Windows limits typed input to 15 digits in the converter.
    static constexpr int MaxDigits = 15;

    // Uses calc's shared exchange rate table (the notepad uses the same).
    explicit Converter(RateTable *rates, QObject *parent = nullptr);
    // With a rate table of its own (see RateTable for the arguments); tests
    // pass a temp dir and file:// URLs so they never touch the network.
    explicit Converter(const QString &cacheDir = {}, const QUrl &ecbUrl = {}, const QUrl &marketUrl = {},
                       const QString &bundledDir = QStringLiteral("/usr/share/qalculate"), QObject *parent = nullptr);
    ~Converter() override;

    QStringList categories() const;
    int category() const { return m_category; }
    void setCategory(int category);
    QVariantList currentUnits() const { return units(m_category); }
    int fromUnit() const { return m_fromUnit; }
    void setFromUnit(int index);
    int toUnit() const { return m_toUnit; }
    void setToUnit(int index);
    QString fromValue() const { return m_fromValue; }
    QString toValue() const { return m_toValue; }
    int activeField() const { return m_activeField; }
    void setActiveField(int field);
    QVariantList suggestions() const { return m_suggestions; }
    QStringList disabledCommands() const { return m_disabledCommands; }
    bool negateEnabled() const;
    bool isCurrency() const { return m_category == Currency; }
    QString ratesDate() const;
    QString ratesStatus() const;
    // "offline", "outdated" or empty: what ratesStatus() says, as one word
    // for the note of a kept conversion (F-012).
    QString ratesState() const;
    bool ratesLoading() const;
    QString currencyRatio() const { return m_currencyRatio; }

    // [{name, abbreviation}] for one category, in Windows order. Currency
    // lists EUR plus every currency the cached rates know, sorted by name.
    Q_INVOKABLE QVariantList units(int category) const;
    // Keypad: "0"–"9", ".", "back", "CE" (and "C", the same), "negate".
    Q_INVOKABLE void press(const QString &command);
    // Exchanges the two units; the typed number stays in the active field.
    Q_INVOKABLE void swap();
    // Fetches fresh exchange rates now (ignored while a fetch is running).
    Q_INVOKABLE void refreshRates();
    // Digits (main row and numpad), "." and ",", Backspace, Delete/Escape → CE,
    // F9 → negate where allowed. Returns true when the key was used.
    Q_INVOKABLE bool handleKey(int key, const QString &text, int modifiers);
    // The active field's value without grouping, for the clipboard.
    Q_INVOKABLE QString copyText() const;
    // The converted value (the other field) without grouping, for the clipboard.
    Q_INVOKABLE QString copyConverted() const;
    // Puts a pasted plain number into the active field; false if it is none.
    Q_INVOKABLE bool paste(const QString &text);

    // An amount of money for the notepad: the currency's minor units like
    // the converter, whole amounts without a point, grouped
    // ("1,047,533.09"), but rounded commercially (0.125 → 0.13). Empty when
    // the amount is not zero but would show as zero (0.001 €): the caller
    // then shows it with all its digits.
    static QString formatAmount(const Real &value, const QString &code);

    // The ECB rates file and URL in use (for diagnostics and tests).
    QString cacheFile() const;
    QUrl ratesUrl() const;
    RateTable *rateTable() const { return m_rates; }

signals:
    void categoryChanged();
    void unitsChanged();
    void fromUnitChanged();
    void toUnitChanged();
    void fromValueChanged();
    void toValueChanged();
    void activeFieldChanged();
    void suggestionsChanged();
    void disabledCommandsChanged();
    void ratesChanged();
    void currencyRatioChanged();

private:
    struct UnitDef {
        const char *name;         // English plural name, Windows wording
        const char *abbreviation; // Windows abbreviation
        const char *factor;       // exact factor to the category's base unit, e.g. "0.3048*4.4482216152605"
        bool whimsical;           // only used for "About equal to" (jumbo jets, bananas, …)
    };
    struct CategoryDef {
        const char *name;
        QVector<UnitDef> units; // listed units first (Windows order), whimsical last
        int defaultFrom;
        int defaultTo;
        bool supportsNegative;
    };
    struct CurrencyRate {
        QString code;
        QString name;
        Real rate; // units per 1 EUR
    };

    static const QVector<CategoryDef> &definitions();
    static Real evaluateFactor(const char *expression);
    static int currencyFractionDigits(const QString &code);
    static QString currencyName(const QString &code);

    int unitCount(int category) const;
    // Converts `value` from unit `from` to unit `to` of the current category.
    Real convert(const Real &value, int from, int to) const;
    Real convertLinear(const Real &value, const Real &fromFactor, const Real &toFactor) const;
    Real convertTemperature(const Real &value, int from, int to) const;

    int activeUnit() const { return m_activeField == 0 ? m_fromUnit : m_toUnit; }
    int otherUnit() const { return m_activeField == 0 ? m_toUnit : m_fromUnit; }
    // Recomputes the inactive field from the typed input, then refreshes.
    void recalculate();
    // Pushes m_input/m_output into the display properties and signals changes.
    void refresh();
    QVariantList computeSuggestions() const;
    QStringList computeDisabledCommands() const;
    // After a switch the next key starts a new number from 0.
    void startNumber();
    void appendDigit(QChar digit);
    void rememberUnits();
    void restoreUnits(int category);

    // Formatting helpers (all text uses '.' and ',' grouping like the UI).
    static QString group(const QString &plain);
    static QString plainText(const Real &value, int significantDigits);
    static QString formatResult(const Real &value);
    static QString scientificText(const Real &value);
    static QString formatFixed(const Real &value, int decimals);
    QString formatCurrency(const Real &value, int toIndex) const;
    static QString currencyAmount(const Real &value, const QString &code, bool commercial);
    QString computeCurrencyRatio() const;
    // Cuts typed decimals the active currency does not have (1.23 EUR → 1 JPY).
    void fitInputToCurrency();

    // Currency rates.
    void init();
    // Takes the currencies from the rate table.
    void applyRates();
    int currencyIndex(const QString &code) const;

    int m_category = Currency;
    int m_fromUnit = 0;
    int m_toUnit = 0;
    int m_activeField = 0;
    QString m_input = QStringLiteral("0");  // what the user typed in the active field
    QString m_output = QStringLiteral("0"); // the inactive field, unformatted
    bool m_switched = false;                // next key (except negate) starts a new number
    bool m_pendingMinus = false;            // ± pressed before the first digit, in a category without it
    QVector<QPair<int, int>> m_unitChoice;  // remembered (from, to) per category
    QString m_currencyFrom = QStringLiteral("EUR");
    QString m_currencyTo = QStringLiteral("USD");

    QString m_fromValue;
    QString m_toValue;
    QVariantList m_suggestions;
    QStringList m_disabledCommands;
    QString m_currencyRatio;

    RateTable *m_rates = nullptr;
    QVector<CurrencyRate> m_currencies; // sorted by name, always contains EUR
};
