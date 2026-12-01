#include "datecalc.h"

#include <QLocale>
#include <QStringList>
#include <array>

namespace {

// Windows's calendar (Windows.Globalization.Calendar on a FILETIME-based
// DateTime) cannot represent dates outside this range; its date math throws
// there and the calculator turns that into "Date out of Bound".
bool supported(QDate date) {
    return date.isValid() && date >= DateCalc::minimumDate() && date <= DateCalc::maximumDate();
}

// One step of Windows's AdjustCalendarDate: add whole years, months or weeks.
// QDate::addYears/addMonths clamp to the last day of the target month
// (Jan 31 + 1 month = Feb 28/29, Feb 29 + 1 year = Feb 28), which is exactly
// what Windows.Globalization.Calendar.AddYears/AddMonths do. An empty result
// stands for the ArgumentException Windows throws beyond its range.
std::optional<QDate> adjust(QDate date, int unit, int amount) {
    QDate result;
    switch (unit) {
    case DateCalc::Year: result = date.addYears(amount); break;
    case DateCalc::Month: result = date.addMonths(amount); break;
    case DateCalc::Week: result = date.addDays(qint64(amount) * 7); break;
    default: result = date; break;
    }
    if (!supported(result))
        return std::nullopt;
    return result;
}

} // namespace

DateCalc::DateCalc(QObject *parent) : QObject(parent) {
    // Windows opens date calculation with every picker on today, which shows
    // "Same dates" and today's date as the add/subtract result.
    const QDate now = today();
    m_fromDate = m_toDate = m_startDate = now;
    updateDifference();
    updateResult();
}

// A faithful port of DateCalculationEngine.TryGetDateDifference. It is not a
// plain "count months, then days": each unit is first estimated from the day
// count (days in the end date's year for years, days in the start date's
// month for months), then nudged up or down until the pivot date lands on or
// just before the end date. This is why Windows answers, for example,
// Jan 31 -> Mar 1 with "1 month, 1 day" and we must answer the same.
std::optional<DateCalc::Duration> DateCalc::dateDifference(QDate first, QDate second, int units) {
    if (!supported(first) || !supported(second))
        return std::nullopt;
    const QDate startDate = first < second ? first : second;
    const QDate endDate = first < second ? second : first;

    QDate pivotDate = startDate;
    qint64 daysDiff = startDate.daysTo(endDate);
    std::array<qint64, 4> difference = {0, 0, 0, 0};

    if ((units & (Year | Month | Week)) != 0) {
        const std::array<qint64, 3> daysIn = {endDate.daysInYear(), startDate.daysInMonth(), 7};
        const std::array<int, 3> unitFlags = {Year, Month, Week};

        for (int index = 0; index < 3; ++index) {
            const QDate tempPivotDate = pivotDate;
            const int unit = unitFlags[index];
            if ((units & unit) == 0)
                continue;

            bool isEndDateHit = false;
            difference[index] = daysDiff / daysIn[index];

            // The day-based estimate can overshoot the end of the supported
            // range (9999-12-31); Windows then backs off one unit at a time.
            while (difference[index] != 0) {
                if (const auto moved = adjust(tempPivotDate, unit, int(difference[index]))) {
                    pivotDate = *moved;
                    break;
                }
                difference[index] -= 1;
            }

            qint64 tempDaysDiff = 0;
            do {
                tempDaysDiff = pivotDate.daysTo(endDate);
                if (tempDaysDiff < 0) {
                    // Overshot the end date: one unit less, and remember that
                    // the next unit up is known to be too much.
                    if (difference[index] == 0)
                        return std::nullopt;
                    difference[index] -= 1;
                    const auto moved = adjust(tempPivotDate, unit, int(difference[index]));
                    if (!moved)
                        return std::nullopt;
                    pivotDate = *moved;
                    isEndDateHit = true;
                } else if (tempDaysDiff > 0) {
                    if (isEndDateHit)
                        break;
                    const auto moved = adjust(tempPivotDate, unit, int(difference[index] + 1));
                    if (!moved)
                        break; // The current pivot is valid; smaller units finish the job.
                    pivotDate = *moved;
                    difference[index] += 1;
                }
            } while (tempDaysDiff != 0);

            const qint64 signedDaysDiff = pivotDate.daysTo(endDate);
            if (signedDaysDiff < 0)
                return std::nullopt;
            daysDiff = signedDaysDiff;
        }
    }

    difference[3] = daysDiff;
    Duration result;
    result.years = int(difference[0]);
    result.months = int(difference[1]);
    result.weeks = int(difference[2]);
    result.days = int(difference[3]);
    return result;
}

// Windows adds the larger units first: years, then months, then days.
std::optional<QDate> DateCalc::addDuration(QDate start, int years, int months, int days) {
    if (!supported(start))
        return std::nullopt;
    QDate date = start;
    if (years != 0) {
        date = date.addYears(years);
        if (!supported(date))
            return std::nullopt;
    }
    if (months != 0) {
        date = date.addMonths(months);
        if (!supported(date))
            return std::nullopt;
    }
    if (days != 0) {
        date = date.addDays(days);
        if (!supported(date))
            return std::nullopt;
    }
    return date;
}

// Windows subtracts in the opposite order to adding: days first, then months,
// then years. It matters for month ends: Mar 10 - (1 month, 10 days) goes via
// Feb 29 to Jan 29, not via Feb 10 to Jan 31.
std::optional<QDate> DateCalc::subtractDuration(QDate start, int years, int months, int days) {
    if (!supported(start))
        return std::nullopt;
    QDate date = start;
    if (days != 0) {
        date = date.addDays(-qint64(days));
        if (!supported(date))
            return std::nullopt;
    }
    if (months != 0) {
        date = date.addMonths(-months);
        if (!supported(date))
            return std::nullopt;
    }
    if (years != 0) {
        date = date.addYears(-years);
        if (!supported(date))
            return std::nullopt;
    }
    return date;
}

QString DateCalc::daysText(qint64 count) {
    // Windows prints the plain number (only its digits are localized, no
    // thousands separator), so "2918987 days", not "2,918,987 days".
    return qAbs(count) == 1 ? tr("%1 day").arg(count) : tr("%1 days").arg(count);
}

QVariantMap DateCalc::difference(QDate from, QDate to) const {
    QVariantMap map;
    const auto inDays = dateDifference(from, to, Day);
    if (!inDays) {
        // Windows shows "Calculation failed" when the engine gives up.
        map.insert("text", tr("Calculation failed"));
        map.insert("days", QString());
        map.insert("same", false);
        map.insert("inDays", false);
        map.insert("failed", true);
        map.insert("years", 0);
        map.insert("months", 0);
        map.insert("weeks", 0);
        map.insert("dayCount", 0);
        map.insert("totalDays", 0);
        return map;
    }
    const Duration all = dateDifference(from, to, AllUnits).value_or(*inDays);

    QString text;
    QString days;
    bool same = false;
    bool onlyDays = false;
    if (inDays->days == 0) {
        same = true;
        onlyDays = true;
        text = tr("Same dates");
    } else if (all.years == 0 && all.months == 0 && all.weeks == 0) {
        // Less than a week: one line only, the total in days.
        onlyDays = true;
        text = daysText(inDays->days);
    } else {
        QStringList parts;
        if (all.years > 0)
            parts << (all.years == 1 ? tr("%1 year") : tr("%1 years")).arg(all.years);
        if (all.months > 0)
            parts << (all.months == 1 ? tr("%1 month") : tr("%1 months")).arg(all.months);
        if (all.weeks > 0)
            parts << (all.weeks == 1 ? tr("%1 week") : tr("%1 weeks")).arg(all.weeks);
        if (all.days > 0 || parts.isEmpty())
            parts << daysText(all.days);
        // Windows joins with the locale's list separator plus a space; the
        // UI is English, so that is ", ".
        text = parts.join(QStringLiteral(", "));
        days = daysText(inDays->days);
    }

    map.insert("text", text);
    map.insert("days", days);
    map.insert("same", same);
    map.insert("inDays", onlyDays);
    map.insert("failed", false);
    map.insert("years", all.years);
    map.insert("months", all.months);
    map.insert("weeks", all.weeks);
    map.insert("dayCount", all.days);
    map.insert("totalDays", inDays->days);
    return map;
}

QDate DateCalc::add(QDate from, bool subtract, int years, int months, int days) const {
    const auto result = subtract ? subtractDuration(from, years, months, days) : addDuration(from, years, months, days);
    return result.value_or(QDate());
}

QString DateCalc::addText(QDate from, bool subtract, int years, int months, int days) const {
    return formatDate(add(from, subtract, years, months, days));
}

QString DateCalc::formatDate(QDate date) const { return longDate(date); }

QString DateCalc::longDate(QDate date) {
    // Windows's exact text, capital B included.
    if (!supported(date))
        return tr("Date out of Bound");
    // Windows uses the "longdate" format of the display language; the UI is
    // English, so the US long date is used regardless of the system locale.
    return QLocale(QLocale::English, QLocale::UnitedStates).toString(date, QStringLiteral("dddd, MMMM d, yyyy"));
}

QDate DateCalc::today() const { return QDate::currentDate(); }

bool DateCalc::inRange(QDate date) const { return supported(date); }

QString DateCalc::copyText() const { return m_differenceMode ? m_differenceText : m_resultText; }

bool DateCalc::handleKey(int key, const QString &text, int modifiers) {
    Q_UNUSED(key);
    Q_UNUSED(text);
    Q_UNUSED(modifiers);
    return false;
}

void DateCalc::reset() {
    const QDate now = today();
    setFromDate(now);
    setToDate(now);
    setStartDate(now);
    setYears(0);
    setMonths(0);
    setDays(0);
}

void DateCalc::setDifferenceMode(bool on) {
    if (m_differenceMode == on)
        return;
    m_differenceMode = on;
    // Windows carries the "From" date over when the sub-mode changes, so the
    // date the user picked stays put.
    if (on)
        setFromDate(m_startDate);
    else
        setStartDate(m_fromDate);
    emit differenceModeChanged();
}

// Dates outside 1601..9999 cannot be picked in Windows; an invalid or
// out-of-range date is ignored so the model always holds a usable date.
void DateCalc::setFromDate(QDate date) {
    if (!supported(date) || date == m_fromDate)
        return;
    m_fromDate = date;
    emit fromDateChanged();
    updateDifference();
}

void DateCalc::setToDate(QDate date) {
    if (!supported(date) || date == m_toDate)
        return;
    m_toDate = date;
    emit toDateChanged();
    updateDifference();
}

void DateCalc::setStartDate(QDate date) {
    if (!supported(date) || date == m_startDate)
        return;
    m_startDate = date;
    emit startDateChanged();
    updateResult();
}

void DateCalc::setSubtract(bool on) {
    if (m_subtract == on)
        return;
    m_subtract = on;
    emit subtractChanged();
    updateResult();
}

// Windows offers 0..999 in each offset drop-down.
void DateCalc::setYears(int value) {
    value = qBound(0, value, maxOffset());
    if (value == m_years)
        return;
    m_years = value;
    emit yearsChanged();
    updateResult();
}

void DateCalc::setMonths(int value) {
    value = qBound(0, value, maxOffset());
    if (value == m_months)
        return;
    m_months = value;
    emit monthsChanged();
    updateResult();
}

void DateCalc::setDays(int value) {
    value = qBound(0, value, maxOffset());
    if (value == m_days)
        return;
    m_days = value;
    emit daysChanged();
    updateResult();
}

void DateCalc::updateDifference() {
    const QVariantMap map = difference(m_fromDate, m_toDate);
    const QString text = map.value("text").toString();
    const QString days = map.value("days").toString();
    const bool same = map.value("same").toBool();
    if (text == m_differenceText && days == m_differenceDays && same == m_sameDates)
        return;
    m_differenceText = text;
    m_differenceDays = days;
    m_sameDates = same;
    emit differenceChanged();
}

void DateCalc::updateResult() {
    const QDate date = add(m_startDate, m_subtract, m_years, m_months, m_days);
    const QString text = formatDate(date);
    const bool outOfBound = !date.isValid();
    if (date == m_resultDate && text == m_resultText && outOfBound == m_outOfBound)
        return;
    m_resultDate = date;
    m_resultText = text;
    m_outOfBound = outOfBound;
    emit resultChanged();
}
