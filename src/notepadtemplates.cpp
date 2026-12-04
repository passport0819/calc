#include "notepadtemplates.h"

namespace NotepadTemplates {

const QList<Template> &all() {
    static const QList<Template> list = {
        {QStringLiteral("Price per unit"), QStringLiteral("unit price per kg compare Grundpreis Preis pro Kilo"),
         {QStringLiteral("price = 4.99 €"), QStringLiteral("amount = 500 g"), QStringLiteral("price / amount in €/kg")}},
        {QStringLiteral("Markup in percent"), QStringLiteral("surcharge Aufschlag Prozent"),
         {QStringLiteral("cost = 80 €"), QStringLiteral("markup = 25 %"), QStringLiteral("cost + markup")}},
        {QStringLiteral("Discount"), QStringLiteral("sale reduction percent off Rabatt Nachlass"),
         {QStringLiteral("price = 120 €"), QStringLiteral("discount = 15 %"), QStringLiteral("price - discount")}},
        {QStringLiteral("Gross and net with VAT"), QStringLiteral("value added tax sales tax Mehrwertsteuer MwSt brutto netto"),
         {QStringLiteral("net = 100 €"), QStringLiteral("VAT = 19 %"), QStringLiteral("gross = net + VAT"),
          QStringLiteral("gross - net")}},
        {QStringLiteral("Split a bill with tip"), QStringLiteral("restaurant share people Trinkgeld Rechnung teilen"),
         {QStringLiteral("bill = 86.40 €"), QStringLiteral("tip = 10 %"), QStringLiteral("people = 4"),
          QStringLiteral("total = bill + tip"), QStringLiteral("total / people")}},
        {QStringLiteral("Fuel consumption l/100 km"), QStringLiteral("car petrol gas mileage Verbrauch Benzin Auto"),
         {QStringLiteral("fuel = 42 l"), QStringLiteral("distance = 600 km"), QStringLiteral("fuel / distance × 100 km")}},
        {QStringLiteral("Hourly wage"), QStringLiteral("salary pay per hour Stundenlohn Gehalt"),
         {QStringLiteral("pay = 3200 €"), QStringLiteral("time worked = 160 h"), QStringLiteral("pay / time worked")}},
        {QStringLiteral("Percent change"), QStringLiteral("increase decrease growth difference Veränderung Prozent"),
         {QStringLiteral("before = 80"), QStringLiteral("after = 92"), QStringLiteral("(after - before) / before in %")}},
        {QStringLiteral("Rule of three"), QStringLiteral("proportion ratio Dreisatz"),
         {QStringLiteral("cost = 7.50 €"), QStringLiteral("weight = 3 kg"), QStringLiteral("cost / weight × 5 kg")}},
        {QStringLiteral("Interest for one year"), QStringLiteral("savings rate bank Zinsen Sparen Jahr"),
         {QStringLiteral("capital = 5000 €"), QStringLiteral("rate = 3.5 %"), QStringLiteral("capital × rate")}},
        // A margin is a share of the price, a markup one of the cost.
        {QStringLiteral("Margin in percent"), QStringLiteral("profit share of the price Marge Gewinnspanne Handelsspanne"),
         {QStringLiteral("price = 100 €"), QStringLiteral("cost = 80 €"), QStringLiteral("(price - cost) / price in %")}},
    };
    return list;
}

} // namespace NotepadTemplates
