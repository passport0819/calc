#pragma once

#include <functional>

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

// A word or number in a notepad line that can mean two things. Calc does not
// guess: it asks, and the answer holds for this line ("this time") or for
// every line from now on ("always", kept in calc's settings).
struct FreeTextQuestion {
    // "comma3" (1,000), "dot3" (1.000), "pfund", "bits:<word>" (kb, Mb, ...),
    // "inch" (5 in cm) or "date" (1/2/2026, 2026-02-01).
    QString key;
    // What is asked about, as typed: "“1,000”".
    QString subject;
    // Option ids for the answer, and their labels for the buttons.
    QStringList options;
    QStringList labels;
};

// Turns what the user typed in German or English into the English expression
// libqalculate reads, word by word against fixed lists: numbers with a
// decimal comma or point, conversion words ("in", "nach", "to"), German
// operator words ("mal", "geteilt durch", "Wurzel aus", "19 % von 340") and
// German and English unit names. A word that is in no list is reported, not
// passed on: libqalculate would split it into units ("hallo" -> ha·L·L·o).
//
// References to notepad names arrive already replaced by Qalc's reference
// variables ("zzcalcref3") and pass through.
class FreeText {
public:
    struct Translation {
        QString english;
        // Questions not answered by choices; nothing may be calculated then.
        QList<FreeTextQuestion> questions;
        // Keys of the questions this line raised and choices answered.
        QStringList answered;
        // The first word or number that is not understood, as typed.
        QString unknownWord;
        // A currency was typed that calc has no exchange rate for.
        bool currency = false;
        // The line has dollars and cents ("20 $ + 50 cents", "5 CAD + 50
        // ct"), the dollars of any currency named a dollar (setDollarCodes),
        // typed or through a name (Context::dollarReferences): calc's cent
        // is the euro's, so the line is refused.
        bool centsWithDollars = false;
        // A number, a reference or a constant appears, so the line is meant
        // as a calculation rather than as a note.
        bool hasValue = false;
        // The line ends half-way ("5 +", "5 kg in", "(3 + 4"); english holds
        // the complete part.
        bool partial = false;
        // Where the conversion word ("in", "to", "→") starts in the input;
        // -1 without a conversion.
        int conversionAt = -1;
        // Where what the conversion converts ends, when that is not at the
        // conversion word: "5 in cm" read as inches converts "5 in", so a
        // new target goes behind the "in" ("5 in in mm"). -1 otherwise.
        int conversionBaseEnd = -1;
        // A clock time in hours was read ("1:30 h"): a time the line comes
        // to is shown in hours (1.5 h), unless a conversion says otherwise.
        bool clockHours = false;
        // Money and a unit next to each other with no operator between them
        // ("45 € Bar", "Monat 50 €", "(20 €) h"), as typed; empty for none.
        // libqalculate would multiply the two, so nothing may be calculated
        // then. A price per unit multiplies as always ("12 €/h 3 h", "(2 h)
        // 20 €/h"), as does a name behind a unit ("3 h Lohn"). Only set when
        // every word is understood.
        QString moneyUnit;
        // A word of Context::refusedNames used bare (see there), as typed
        // and in English ("Stunden", "h"); nothing may be calculated then.
        QString refusedName;
        QString refusedEnglish;
        // The word is a constant ("pi"), not a unit.
        bool refusedConstant = false;
        // "1/2/2026" or "2026-02-01" that the user said is a date, as typed:
        // libqalculate must not calculate the line; the notepad calculates
        // it as a date (NotepadDates) or refuses it.
        QString date;
    };

    // What the lines above a line say about its words.
    struct Context {
        // References ("zzcalcref3") that hold an amount of money.
        QSet<QString> moneyReferences;
        // References whose value has dollars in it ("5 $", "20 $/h", "5 CAD"):
        // cents typed beside one are refused, as beside a typed dollar.
        QSet<QString> dollarReferences;
        // Words calc reads itself that a line above tried to use as a name,
        // in lower case ("stunden" after "Stunden = 8"). One of them used
        // bare is most likely that name: at the start, behind an operator or
        // an opening parenthesis, with no number on either side. It is a
        // unit as always behind a number or another unit ("3 Stunden", "5 kW
        // h"), in front of a number ("EUR 20"), in a price or rate per unit
        // ("20 €/h", "20 € pro Stunde") and as the target of a conversion;
        // divided by with a space or a word ("160 € / Stunden", "durch
        // Stunden") it is used as a value.
        QSet<QString> refusedNames;
    };

    // choices: question key -> option id.
    static Translation translate(const QString &input, const QMap<QString, QString> &choices = {},
                                 const Context &context = Context());

    // True for a word FreeText reads itself (a unit, function, operator or
    // conversion word, or "kb", "Pfund" that ask), spelled as calc reads
    // it: such a word cannot name a line. Words calc reads only since after
    // 0.6.4 ("N", "Bar", "Mio", "Promille") are not reserved: a notepad
    // written before may name a line with them, and below that line the
    // name holds. A name of several words is never reserved, as in 0.6.4.
    static bool isReserved(const QString &name);

    // True for a name of several words that calc could read as its own
    // words: all of them are calc's, they are one of calc's phrases ("light
    // year"), or it begins or ends with a word that joins ("pro Kopf",
    // "Kosten in"). Right after an amount ("1000 € pro Kopf") such a name
    // is not used: the line is refused.
    static bool readsAsOwnWords(const QString &name);
    // Whether text ends in a number, with the units, currency or amount in
    // words after it ("50", "1000 €", "50 km").
    static bool endsWithAmount(const QString &text);

    // The currency codes calc has rates for ("EUR", "USD", ...); set by
    // Qalc whenever rates are loaded. Codes typed in upper case are read
    // as currencies only when they are in this set.
    static void setCurrencyCodes(const QSet<QString> &codes);
    // The codes of every currency but the euro ("USD", "CAD", "GBP"; until
    // 0.8.0 only those named a dollar): cents beside any of them are refused
    // (Translation::centsWithDollars).
    // Set by Qalc with the currency codes; "USD" counts without it.
    static void setDollarCodes(const QSet<QString> &codes);

    // How many of the second unit make one of the first, as FreeText writes
    // them ("kg", "g" -> 1000), and 0 when they are not of one kind; set by
    // Qalc. "2 kg 500 g" is one amount only when each unit is smaller than
    // the one before. Without it, amounts next to each other are not
    // understood.
    static void setUnitRatio(std::function<double(const QString &, const QString &)> ratio);
    // Whether the square (2) or cube (3) root of a unit, as FreeText writes
    // it ("m^2", "L", "km/h"), is a plain unit again; set by Qalc. A root
    // without parentheses takes the unit after its number only then.
    static void setPlainRoot(std::function<bool(const QString &, int)> check);
    // Counts the changes made by the setters above: a line read before a
    // change may read differently after it.
    static int generation();

    // The English names FreeText can produce for units, functions and
    // constants, for the check that libqalculate knows every one of them.
    static QStringList englishNames();

    // Where the numbers are in a line, as FreeText reads them: each is
    // {start, length} of a number as typed ("12,50", "1e5"). The AI
    // fallback replaces exactly these with placeholders before anything
    // leaves the computer. A number grouped with spaces ("10 000") counts as
    // its groups here.
    static QList<QPair<int, int>> numberSpans(const QString &input);
    // Whether a digit stands outside a word ("5", "5 kg", "3D", but not
    // "H2O" or "A4"): where translate() would find a number. One pass over
    // the characters, for lines too long to be read.
    static bool hasNumber(const QString &input);
};
