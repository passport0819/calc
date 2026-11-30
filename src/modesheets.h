#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

#include "sheetlist.h"

class CalcEngine;
class Converter;
class DateCalc;
class Finance;
class ProgrammerEngine;

// The tabs of every mode but Standard (whose sheets are the notepad's), and
// the converter's list (0.12.0). It fills them: a calculation the Simple or
// Scientific keypad finishes goes into the tab shown of that mode, one of
// Programmer into Programmer's; Date, Finance and the converter have no
// "=", so keep() takes what they show when the user asks for it.
class ModeSheets : public QObject {
    Q_OBJECT
    Q_PROPERTY(SheetList *simple READ simple CONSTANT)
    Q_PROPERTY(SheetList *scientific READ scientific CONSTANT)
    Q_PROPERTY(SheetList *programmer READ programmer CONSTANT)
    Q_PROPERTY(SheetList *date READ date CONSTANT)
    Q_PROPERTY(SheetList *finance READ finance CONSTANT)
    Q_PROPERTY(SheetList *converter READ converter CONSTANT)

public:
    ModeSheets(CalcEngine *calc, ProgrammerEngine *programmer, DateCalc *date, Finance *finance,
               Converter *converter, QObject *parent = nullptr);

    SheetList *simple() const { return m_simple; }
    SheetList *scientific() const { return m_scientific; }
    SheetList *programmer() const { return m_programmer; }
    SheetList *date() const { return m_date; }
    SheetList *finance() const { return m_finance; }
    SheetList *converter() const { return m_converter; }

    // The list of a mode, or nullptr for Standard and unknown modes.
    Q_INVOKABLE SheetList *forMode(const QString &mode) const;

    // Date, Finance, converter: puts the calculation shown into the list
    // shown. False when there is no result, or it is the last entry already.
    Q_INVOKABLE bool keep(const QString &mode);

    // The entry keep() would add, without adding it (for the tests and the
    // exports); an empty expression when there is none.
    SheetList::Entry dateEntry() const;
    SheetList::Entry financeEntry() const;
    SheetList::Entry converterEntry() const;

    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);

signals:
    void stateChanged();

private:
    CalcEngine *m_calc;
    ProgrammerEngine *m_programmerEngine;
    DateCalc *m_dateCalc;
    Finance *m_financeModel;
    Converter *m_converterModel;
    SheetList *m_simple;
    SheetList *m_scientific;
    SheetList *m_programmer;
    SheetList *m_date;
    SheetList *m_finance;
    SheetList *m_converter;
};
