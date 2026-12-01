#pragma once

#include <QDate>
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <optional>

// Date calculation mode, modelled on the Windows Calculator's date calculator
// (DateCalculationEngine + DateCalculatorViewModel in microsoft/calculator).
//
// Two ways to use it from QML:
//  - stateless helpers: difference(), add(), addText(), formatDate(), today();
//  - a stateful model that mirrors the Windows view model, so the page can bind
//    its pickers to fromDate/toDate/startDate/years/months/days/subtract and
//    show differenceText/differenceDays or resultText without any logic.
// All dates are plain calendar dates (no time, no time zone).
class DateCalc : public QObject {
    Q_OBJECT

    // Which of the two Windows sub-modes is shown: "Difference between dates"
    // (true) or "Add or subtract days" (false).
    Q_PROPERTY(bool differenceMode READ differenceMode WRITE setDifferenceMode NOTIFY differenceModeChanged)

    // Inputs of "Difference between dates".
    Q_PROPERTY(QDate fromDate READ fromDate WRITE setFromDate NOTIFY fromDateChanged)
    Q_PROPERTY(QDate toDate READ toDate WRITE setToDate NOTIFY toDateChanged)

    // Inputs of "Add or subtract days". years/months/days are 0..maxOffset.
    Q_PROPERTY(QDate startDate READ startDate WRITE setStartDate NOTIFY startDateChanged)
    Q_PROPERTY(bool subtract READ subtract WRITE setSubtract NOTIFY subtractChanged)
    Q_PROPERTY(int years READ years WRITE setYears NOTIFY yearsChanged)
    Q_PROPERTY(int months READ months WRITE setMonths NOTIFY monthsChanged)
    Q_PROPERTY(int days READ days WRITE setDays NOTIFY daysChanged)

    // Outputs of "Difference between dates". differenceText is the big line
    // ("1 year, 2 months, 1 week, 3 days", "Same dates", "5 days");
    // differenceDays is the second line ("441 days"), empty when the big line
    // already is in days only (Windows shows one line then).
    Q_PROPERTY(QString differenceText READ differenceText NOTIFY differenceChanged)
    Q_PROPERTY(QString differenceDays READ differenceDays NOTIFY differenceChanged)
    Q_PROPERTY(bool sameDates READ sameDates NOTIFY differenceChanged)

    // Outputs of "Add or subtract days". resultDate is invalid when outOfBound.
    Q_PROPERTY(QDate resultDate READ resultDate NOTIFY resultChanged)
    Q_PROPERTY(QString resultText READ resultText NOTIFY resultChanged)
    Q_PROPERTY(bool outOfBound READ outOfBound NOTIFY resultChanged)

    // Limits for the date pickers and the offset spin boxes.
    Q_PROPERTY(QDate minimumDate READ minimumDate CONSTANT)
    Q_PROPERTY(QDate maximumDate READ maximumDate CONSTANT)
    Q_PROPERTY(int maxOffset READ maxOffset CONSTANT)

public:
    // Bit flags that choose which units a difference is broken down into,
    // like Windows's DateUnit. Day is always filled with the remainder.
    enum Unit { Year = 0x01, Month = 0x02, Week = 0x04, Day = 0x08, AllUnits = 0x0F };

    struct Duration {
        int years = 0;
        int months = 0;
        int weeks = 0;
        int days = 0;
        bool operator==(const Duration &other) const {
            return years == other.years && months == other.months && weeks == other.weeks && days == other.days;
        }
    };

    explicit DateCalc(QObject *parent = nullptr);

    // The Windows engine, usable without a QObject. Each returns nothing when
    // the calculation leaves the supported range 1601-01-01 .. 9999-12-31.
    static std::optional<Duration> dateDifference(QDate first, QDate second, int units);
    static std::optional<QDate> addDuration(QDate start, int years, int months, int days);
    static std::optional<QDate> subtractDuration(QDate start, int years, int months, int days);

    // Returns {text, days, same, inDays, failed, years, months, weeks,
    // dayCount, totalDays}. The order of the two dates does not matter.
    Q_INVOKABLE QVariantMap difference(QDate from, QDate to) const;
    // Returns the resulting date, or an invalid QDate when out of bound.
    Q_INVOKABLE QDate add(QDate from, bool subtract, int years, int months, int days) const;
    // Like add(), but already as display text ("Date out of Bound" when out of bound).
    Q_INVOKABLE QString addText(QDate from, bool subtract, int years, int months, int days) const;
    // "Thursday, November 12, 2026" in US English, whatever the system locale.
    Q_INVOKABLE QString formatDate(QDate date) const;
    // formatDate() without an object, for the notepad's dates.
    static QString longDate(QDate date);
    // "1 day", "41 days", "-41 days": a number of days as the Date mode writes it.
    static QString daysText(qint64 count);
    static bool inSupportedRange(QDate date) { return date.isValid() && date >= minimumDate() && date <= maximumDate(); }
    Q_INVOKABLE QDate today() const;
    Q_INVOKABLE bool inRange(QDate date) const;

    // The text the copy command puts on the clipboard: the result line of the
    // current sub-mode, like Windows's copy in date calculation.
    Q_INVOKABLE QString copyText() const;
    // Windows has no calculator key bindings in date calculation; mode
    // switching (Alt+1..4) and copy are handled by the window. Always false.
    Q_INVOKABLE bool handleKey(int key, const QString &text, int modifiers);
    // Puts every date back to today and every offset back to 0.
    Q_INVOKABLE void reset();

    bool differenceMode() const { return m_differenceMode; }
    QDate fromDate() const { return m_fromDate; }
    QDate toDate() const { return m_toDate; }
    QDate startDate() const { return m_startDate; }
    bool subtract() const { return m_subtract; }
    int years() const { return m_years; }
    int months() const { return m_months; }
    int days() const { return m_days; }
    QString differenceText() const { return m_differenceText; }
    QString differenceDays() const { return m_differenceDays; }
    bool sameDates() const { return m_sameDates; }
    QDate resultDate() const { return m_resultDate; }
    QString resultText() const { return m_resultText; }
    bool outOfBound() const { return m_outOfBound; }
    static QDate minimumDate() { return QDate(1601, 1, 1); }
    static QDate maximumDate() { return QDate(9999, 12, 31); }
    static int maxOffset() { return 999; }

    void setDifferenceMode(bool on);
    void setFromDate(QDate date);
    void setToDate(QDate date);
    void setStartDate(QDate date);
    void setSubtract(bool on);
    void setYears(int value);
    void setMonths(int value);
    void setDays(int value);

signals:
    void differenceModeChanged();
    void fromDateChanged();
    void toDateChanged();
    void startDateChanged();
    void subtractChanged();
    void yearsChanged();
    void monthsChanged();
    void daysChanged();
    void differenceChanged();
    void resultChanged();

private:
    void updateDifference();
    void updateResult();

    bool m_differenceMode = true;
    QDate m_fromDate;
    QDate m_toDate;
    QDate m_startDate;
    bool m_subtract = false;
    int m_years = 0;
    int m_months = 0;
    int m_days = 0;
    QString m_differenceText;
    QString m_differenceDays;
    bool m_sameDates = true;
    QDate m_resultDate;
    QString m_resultText;
    bool m_outOfBound = false;
};
