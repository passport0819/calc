#include "modesheets.h"

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "programmer.h"

namespace {

QString radixName(int radix) {
    switch (radix) {
    case 16: return QStringLiteral("HEX");
    case 8: return QStringLiteral("OCT");
    case 2: return QStringLiteral("BIN");
    default: return QStringLiteral("DEC");
    }
}

// "1 year, 2 months, 3 days"; nothing at all is "0 days".
QString offsetText(int years, int months, int days) {
    QStringList parts;
    if (years)
        parts << (years == 1 ? QStringLiteral("1 year") : QStringLiteral("%1 years").arg(years));
    if (months)
        parts << (months == 1 ? QStringLiteral("1 month") : QStringLiteral("%1 months").arg(months));
    if (days || parts.isEmpty())
        parts << (days == 1 ? QStringLiteral("1 day") : QStringLiteral("%1 days").arg(days));
    return parts.join(QStringLiteral(", "));
}

// A unit as the list writes it: its symbol, else its name.
QString unitText(const QVariantList &units, int index) {
    const QVariantMap unit = units.value(index).toMap();
    const QString abbreviation = unit.value(QStringLiteral("abbreviation")).toString();
    return abbreviation.isEmpty() ? unit.value(QStringLiteral("name")).toString() : abbreviation;
}

} // namespace

ModeSheets::ModeSheets(CalcEngine *calc, ProgrammerEngine *programmer, DateCalc *date, Finance *finance,
                       Converter *converter, QObject *parent)
    : QObject(parent), m_calc(calc), m_programmerEngine(programmer), m_dateCalc(date), m_financeModel(finance),
      m_converterModel(converter), m_simple(new SheetList(QStringLiteral("simple"), this)),
      m_scientific(new SheetList(QStringLiteral("scientific"), this)),
      m_programmer(new SheetList(QStringLiteral("programmer"), this)),
      m_date(new SheetList(QStringLiteral("date"), this)), m_finance(new SheetList(QStringLiteral("finance"), this)),
      m_converter(new SheetList(QStringLiteral("converter"), this)) {
    for (SheetList *list : {m_simple, m_scientific, m_programmer, m_date, m_finance, m_converter})
        connect(list, &SheetList::stateChanged, this, &ModeSheets::stateChanged);
    // The keypads' "=": the engine is shared by Simple and Scientific; which
    // of them is shown says its `scientific`.
    connect(m_calc, &CalcEngine::calculationDone, this, [this](const QString &expression, const QString &result) {
        (m_calc->scientific() ? m_scientific : m_simple)->addEntry(expression, result);
    });
    connect(m_programmerEngine, &ProgrammerEngine::calculationDone, this,
            [this](const QString &expression, const QString &result) {
                m_programmer->addEntry(expression, result, radixName(m_programmerEngine->radix()));
            });
}

SheetList *ModeSheets::forMode(const QString &mode) const {
    if (mode == QLatin1String("simple"))
        return m_simple;
    if (mode == QLatin1String("scientific"))
        return m_scientific;
    if (mode == QLatin1String("programmer"))
        return m_programmer;
    if (mode == QLatin1String("date"))
        return m_date;
    if (mode == QLatin1String("finance"))
        return m_finance;
    if (mode == QLatin1String("converter"))
        return m_converter;
    return nullptr;
}

bool ModeSheets::keep(const QString &mode) {
    if (mode == QLatin1String("date"))
        return m_date->add(dateEntry());
    if (mode == QLatin1String("finance"))
        return m_finance->add(financeEntry());
    if (mode == QLatin1String("converter"))
        return m_converter->add(converterEntry());
    return false;
}

SheetList::Entry ModeSheets::dateEntry() const {
    SheetList::Entry entry;
    const DateCalc &d = *m_dateCalc;
    if (d.differenceMode()) {
        const QVariantMap difference = d.difference(d.fromDate(), d.toDate());
        if (difference.value(QStringLiteral("failed")).toBool())
            return entry;
        entry.expression = QStringLiteral("From %1 to %2").arg(d.formatDate(d.fromDate()), d.formatDate(d.toDate()));
        entry.result = d.differenceText();
        if (!d.differenceDays().isEmpty())
            entry.result += QStringLiteral(" (%1)").arg(d.differenceDays());
        return entry;
    }
    if (d.outOfBound() || !d.resultDate().isValid())
        return entry;
    entry.expression = QStringLiteral("%1 %2 %3").arg(d.formatDate(d.startDate()),
                                                      d.subtract() ? QStringLiteral("−") : QStringLiteral("+"),
                                                      offsetText(d.years(), d.months(), d.days()));
    entry.result = d.resultText();
    return entry;
}

SheetList::Entry ModeSheets::financeEntry() const {
    SheetList::Entry entry;
    const Finance &f = *m_financeModel;
    if (!f.ok())
        return entry;
    // The fields as typed, in their order; an optional one left empty is
    // not part of the calculation.
    QStringList parts;
    QVariantMap inputs;
    const QVariantMap typed = f.inputs();
    for (const QVariant &value : f.fields()) {
        const QVariantMap field = value.toMap();
        const QString key = field.value(QStringLiteral("key")).toString();
        const QString text = typed.value(key).toString().trimmed();
        inputs.insert(key, text);
        if (!text.isEmpty())
            parts << field.value(QStringLiteral("label")).toString() + QLatin1Char(' ') + text;
    }
    if (f.calculation() == Finance::Compound) {
        parts << QStringLiteral("Compounding %1").arg(Finance::compoundingNames().value(f.compounding()));
        inputs.insert(QStringLiteral("compound.perYear"), Finance::periodsPerYear(f.compounding()));
    }
    entry.expression = Finance::calculations().value(f.calculation()) + QStringLiteral(": ")
                       + parts.join(QStringLiteral(", "));
    entry.result = f.mainLabel() + QLatin1Char(' ') + f.mainValue();
    QStringList more;
    for (const QVariant &value : f.rows()) {
        const QVariantMap row = value.toMap();
        more << row.value(QStringLiteral("label")).toString() + QLatin1Char(' ') + row.value(QStringLiteral("value")).toString();
    }
    entry.note = more.join(QStringLiteral("; "));
    entry.calculation = f.calculation();
    entry.inputs = inputs;
    return entry;
}

SheetList::Entry ModeSheets::converterEntry() const {
    SheetList::Entry entry;
    const Converter &c = *m_converterModel;
    const QVariantList units = c.currentUnits();
    const bool fromTyped = c.activeField() == 0;
    const QString from = (fromTyped ? c.fromValue() : c.toValue()) + QLatin1Char(' ')
                         + unitText(units, fromTyped ? c.fromUnit() : c.toUnit());
    const QString to = (fromTyped ? c.toValue() : c.fromValue()) + QLatin1Char(' ')
                       + unitText(units, fromTyped ? c.toUnit() : c.fromUnit());
    if (units.isEmpty() || c.toValue().isEmpty() || c.fromValue().isEmpty())
        return entry;
    entry.expression = from;
    entry.result = to;
    if (c.isCurrency()) {
        // As the notepad's export: "Updated Sep 28, 2026, offline" (F-012).
        const QString state = c.ratesState();
        entry.note = state.isEmpty() || c.ratesDate().isEmpty() ? c.ratesDate()
                                                                 : c.ratesDate() + QStringLiteral(", ") + state;
    }
    return entry;
}

QJsonObject ModeSheets::saveState() const {
    return {{QStringLiteral("simple"), m_simple->saveState()},
            {QStringLiteral("scientific"), m_scientific->saveState()},
            {QStringLiteral("programmer"), m_programmer->saveState()},
            {QStringLiteral("date"), m_date->saveState()},
            {QStringLiteral("finance"), m_finance->saveState()},
            {QStringLiteral("converter"), m_converter->saveState()}};
}

void ModeSheets::restoreState(const QJsonObject &state) {
    for (SheetList *list : {m_simple, m_scientific, m_programmer, m_date, m_finance, m_converter})
        list->restoreState(state.value(list->kind()).toObject());
}
