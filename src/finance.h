#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <optional>
#include <vector>

#include "real.h"

// Finance mode: four everyday money calculations (compound interest, loan
// payment, savings plan, straight-line depreciation). The user fills in
// fields and reads the result; there are no calculator keys.
//
// Two layers, like DateCalc:
//  - static, QObject-free functions: the formulas on Real, reading a typed
//    field, money formatting and evaluate(), which turns the texts of one
//    calculation's fields into either a result or the reason there is none;
//  - a stateful model the page binds to: the chosen calculation, the texts
//    of its fields, and the outcome as display strings.
//
// calc's rule applies: never a number where calc cannot be sure of it. A
// field that is empty, unreadable or out of range gives no result at all,
// only a reason ("Enter the loan amount"); a stale number never stays.
class Finance : public QObject {
    Q_OBJECT

    // Which calculation is shown (Calculation), and the names of all four.
    Q_PROPERTY(int calculation READ calculation WRITE setCalculation NOTIFY calculationChanged)
    Q_PROPERTY(QStringList calculations READ calculations CONSTANT)
    // The fields of the shown calculation, in order: {key, label, placeholder}.
    Q_PROPERTY(QVariantList fields READ fields NOTIFY calculationChanged)
    // The plain-words assumption line under the shown calculation.
    Q_PROPERTY(QString assumption READ assumption NOTIFY calculationChanged)
    // The text of every field by key ("loan.amount" → "200000"), as typed.
    Q_PROPERTY(QVariantMap inputs READ inputs NOTIFY inputsChanged)
    // Compound interest: index into compoundingNames (Yearly … Monthly).
    Q_PROPERTY(int compounding READ compounding WRITE setCompounding NOTIFY inputsChanged)
    Q_PROPERTY(QStringList compoundingNames READ compoundingNames CONSTANT)

    // The outcome. ok false: mainValue is "—" and reason says why.
    Q_PROPERTY(bool ok READ ok NOTIFY resultChanged)
    Q_PROPERTY(QString reason READ reason NOTIFY resultChanged)
    Q_PROPERTY(QString mainLabel READ mainLabel NOTIFY resultChanged)
    Q_PROPERTY(QString mainValue READ mainValue NOTIFY resultChanged)
    // The further results: [{label, value}], empty when ok is false.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY resultChanged)
    // 0.10.2: the year-by-year plan (loan, savings, compound interest): the
    // column names and one list of texts a year, then a "Total" row; empty
    // without a result and for depreciation.
    Q_PROPERTY(QStringList planHeader READ planHeader NOTIFY resultChanged)
    Q_PROPERTY(QVariantList plan READ plan NOTIFY resultChanged)

public:
    enum Calculation { Compound, Loan, Savings, Depreciation, CalculationCount };
    Q_ENUM(Calculation)

    // Limits of the fields.
    static Real maximumAmount() { return Real(1e15); }
    static Real maximumRate() { return Real(100); }
    static Real maximumYears() { return Real(100); }
    // The periods per year that compounding offers: 1, 2, 4, 12.
    static int periodsPerYear(int compoundingIndex);

    struct Row {
        QString label;
        QString value;
    };
    struct Outcome {
        bool ok = false;
        QString reason;        // why there is no result (ok false)
        QString mainLabel;     // "Monthly payment"
        QString mainValue;     // "1,159.92", or "—"
        Real main;             // the main result before rounding (ok true)
        QList<Row> rows;       // "Total paid", "Total interest", …
        // The plan year by year: a loan's interest, repayment and balance
        // at the year's end; savings' and compound interest's interest and
        // balance. A term that ends within a year has a last, shorter year.
        // The "Total" row uses the same values as rows, so the two agree.
        QStringList planHeader;
        QList<QStringList> plan;
        QString planText;      // the same, tab-separated with plain numbers, for a spreadsheet
    };

    explicit Finance(QObject *parent = nullptr);

    // ---- The formulas, on Real, nothing rounded ----
    // P·(1 + r/m)^periods, r the annual rate in per cent, m periods a year.
    static Real compoundAmount(const Real &principal, const Real &ratePercent, int perYear, int periods);
    // L·i / (1 − (1 + i)^−N) with i = r/12 (r in per cent), N months; L/N at 0 %.
    static Real loanPayment(const Real &amount, const Real &ratePercent, int months);
    // S·(1 + i)^N + D·((1 + i)^N − 1)/i, deposits at each month's end; S + D·N at 0 %.
    static Real savingsAmount(const Real &deposit, const Real &ratePercent, int months, const Real &start);
    // (cost − residual) / life.
    static Real depreciationPerYear(const Real &cost, const Real &residual, const Real &life);
    // cost − after · (cost − residual) / life.
    static Real bookValue(const Real &cost, const Real &residual, const Real &life, const Real &after);

    // ---- Text ----
    // Money with two decimals and digit grouping, like the rest of calc:
    // "1,159.92", "0.00". A tie in cents rounds away from zero.
    static QString money(const Real &value);
    // The same without grouping, for the clipboard: "1159.92".
    static QString plainMoney(const Real &value);

    // How a field's text reads. Empty: nothing typed. Unreadable: not one
    // number. Unclear: one '.' or ',' before exactly three digits
    // ("200.000"), which is 200 thousand in one convention and 200 in the
    // other, so calc does not guess.
    enum ReadState { Number, Empty, Unreadable, Unclear };
    struct Reading {
        ReadState state = Empty;
        Real value;
    };
    // Reads what a user types or pastes, through NumberText::plain (decimal
    // comma or point, grouping, a currency sign at either end). A rate may
    // end in '%'. thousands: the field can hold a thousand at all; where it
    // cannot (a rate, years: at most 100) nothing is unclear, "3.125" can
    // only be the decimal.
    static Reading read(const QString &text, bool percent = false, bool thousands = true);

    // The outcome of one calculation from its fields' texts, keyed as in
    // fields() ("loan.amount", …). Compounding is "compound.perYear" with
    // the value 1, 2, 4 or 12 (1 when missing).
    static Outcome evaluate(int calculation, const QVariantMap &inputs);

    // ---- The model ----
    int calculation() const { return m_calculation; }
    void setCalculation(int calculation);
    static QStringList calculations();
    QVariantList fields() const;
    QString assumption() const;
    QVariantMap inputs() const { return m_inputs; }
    int compounding() const { return m_compounding; }
    void setCompounding(int index);
    static QStringList compoundingNames();

    bool ok() const { return m_outcome.ok; }
    QString reason() const { return m_outcome.reason; }
    QString mainLabel() const { return m_outcome.mainLabel; }
    QString mainValue() const { return m_outcome.mainValue; }
    QVariantList rows() const;
    QStringList planHeader() const { return m_outcome.planHeader; }
    QVariantList plan() const;
    Q_INVOKABLE QString planText() const { return m_outcome.planText; }

    // Sets one field's text and works the result out again.
    Q_INVOKABLE void setInput(const QString &key, const QString &text);
    // Empties every field and puts compounding back to yearly.
    Q_INVOKABLE void clear();
    // 0.10.2: empties the fields of the calculation shown (and puts
    // compounding back to yearly for compound interest); the others keep
    // what was typed.
    Q_INVOKABLE void clearShown();
    // The main result without grouping ("1159.92"); empty with no result.
    Q_INVOKABLE QString copyText() const;
    // Finance has no calculator keys: typing goes into the focused field,
    // and the window handles mode switching and copy. Always false.
    Q_INVOKABLE bool handleKey(int key, const QString &text, int modifiers);

signals:
    void calculationChanged();
    void inputsChanged();
    void resultChanged();

private:
    static void buildPlan(int calculation, const std::vector<Real> &values, int perYear, int periods, Outcome *out);
    void update();

    int m_calculation = Compound;
    int m_compounding = 0;
    QVariantMap m_inputs;
    Outcome m_outcome;
};
