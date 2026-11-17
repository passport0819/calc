# calc — specification

calc is an Omarchy desktop calculator modelled on the **Windows 11 Calculator**
(microsoft/calculator, MIT, open source), built the way Omarchy's own apps are
built (C++17 + Qt Quick 6.12, qmake6, one binary, Material style, follows the
Omarchy theme live). Graphing mode is out of scope. All UI text is English.

The user is not a programmer; he judges the app by using it. Behaviour must
match the Windows Calculator wherever this spec does not say otherwise. When in
doubt, look at the real source: https://github.com/microsoft/calculator
(`src/CalcManager/` — `CEngine/scicomm.cpp`, `CEngine/scidisp.cpp`,
`CEngine/scioper.cpp`, `CEngine/scifunc.cpp`, `Ratpack/conv.cpp`,
`CalculatorManager.cpp`; unit data in `src/CalcViewModel/DataLoaders/UnitConverterDataLoader.cpp`
and `DefaultFromToCurrency.json`; keyboard mapping in
`src/Calculator/Views/*.xaml` (`KeyboardShortcutManager`) and
`src/CalcViewModel/Common/KeyboardShortcutManager.cpp`). Read it with
`gh api` or `curl https://raw.githubusercontent.com/microsoft/calculator/main/<path>`
if you need a detail. Do not copy Microsoft's names, icons or branding; copying
behaviour is fine (MIT).

## Architecture (files and owners)

```
src/real.{h,cpp}         DONE. MPFR 256-bit number type with Windows display formatting.
src/theme.{h,cpp}        DONE. Omarchy colors + shell.toml control tokens + Hyprland rounding.
src/translator.{h,cpp}   DONE. Skill template, English only (src/i18n/en.json).
src/calcengine.{h,cpp}   Standard + Scientific engine, memory, history, its key map.
src/programmer.{h,cpp}   Programmer engine (64-bit integers), memory, its key map.
src/converter.{h,cpp}    Unit converter (12 categories) + currency.
src/ratetable.{h,cpp}    Exchange rates shared by converter and notepad (0.5.0).
src/aihelper.{h,cpp}     AI fallback (0.6.0): masking, prompt, OpenRouter client, answer checks.
src/aikey.{h,cpp}        The OpenRouter key in the desktop keyring (libsecret).
src/aibench.{h,cpp}      calc --ai-verify-list / --ai-bench: test list check and model measurement.
src/AiSettings.qml       Settings dialog of the AI fallback (navigation pane → Settings).
src/datecalc.{h,cpp}     Date calculation.
src/notepad.{h,cpp}      Standard mode since 0.4.0: the notepad of calculations
                         (lines, names, questions, what the keys do).
src/freetext.{h,cpp}     Reads German and English input into libqalculate's
                         English: numbers, conversion words, units, operators.
src/qalc.{h,cpp}         The bridge to libqalculate (linked in, GPL-2.0-or-later).
src/session.{h,cpp}      What survives closing calc; the single-window lock.
src/main.cpp             Wiring: context properties theme, translator, calc,
                         programmer, converter, datecalc, session, notepad.
src/*.qml                The window (UI agent).
tests/test_<module>.cpp  One Qt Test class per module, registered with CALC_TEST.
tests/test_ui.cpp        Drives the real QML offscreen (UI agent).
```

C++ owns all logic and all text that depends on state (error messages, the
expression line, formatted numbers). QML owns layout and interaction only.
Every engine is a `QObject` with `Q_PROPERTY … NOTIFY` for state and
`Q_INVOKABLE` for actions. User-visible strings in C++ go through `tr()`.

Numbers: always `Real` (src/real.h) for Standard, Scientific and Converter,
never `double` for arithmetic. Display strings use `Real::format(maxDigits,
scientific)` and then add digit grouping in the engine (`,` every three
integer digits, `.` decimal point; English format like the UI). Standard
shows 16 significant digits, Scientific 32. While the user is typing a number,
the display shows exactly what was typed (with grouping), e.g. "0.000" stays
"0.000"; Windows limits typed input to 16 digits (Standard) / 32 (Scientific).
After every operation, call `result.snapped(largest operand)` so √2² − 2 and
sin(180°) give exactly 0.

Keyboard: each engine has `Q_INVOKABLE bool handleKey(int key, const QString
&text, int modifiers)` that maps a key press to a command (Windows Calculator
shortcuts, see below) and returns true when it consumed the key. QML forwards
every key press from one root handler; this keeps the mapping testable in C++.
Accept both `.` and `,` as the decimal point (German keyboards' numpad has `,`).
Accept numpad keys (Qt::KeypadModifier) the same as main-row keys. Both
Return and Enter mean `=`.

## Shared engine conventions

- `press(const QString &command)` performs one key. Unknown commands are ignored.
- `display` (QString): the main number line, grouped, or an error text.
- `expression` (QString): the small line above it, e.g. `5 + sqr(3) =`.
  Operators shown as `+ − × ÷` with spaces; functions in Windows's notation:
  `sqr(x)`, `cube(x)`, `√(x)`, `cuberoot(x)`, `1/(x)`, `negate(x)`, `fact(x)`,
  `sin₀(x)` — use the Windows texts from scidisp/`CalculatorManager` resources
  (e.g. `sin₀(30)` for degrees? check source; if unclear use `sin(30)`).
- `error` (bool): the display shows an error message. While in error, all
  keys except digits, `C`, `CE`, `back` and mode changes are disabled (Windows
  greys them out); QML greys keys whose command is in `disabledCommands`
  (QStringList property). The next digit starts fresh.
- Error texts (exactly): "Cannot divide by zero", "Result is undefined"
  (0 ÷ 0), "Invalid input" (√ of negative, log of ≤0, tan(90°), etc.),
  "Overflow" (result beyond 1e+10000 or so, Windows's limit; use what the
  source says, roughly |x| ≥ 1e+10000 in scientific, 1e+10000 in standard too).
- Memory: `memory` (QVariantList of display strings, newest first, like
  Windows) plus `memoryAction(command, index)` with commands `MC`, `MR`, `M+`,
  `M-`, `MS`; index −1 means the whole memory / newest item (MC clears all,
  MR recalls newest, M+ / M- add to the newest, creating it if memory is
  empty, MS stores a new item at the top). Index ≥ 0 targets one item
  (per-item MC removes it, M+ / M- change it, MR recalls it). Memory is
  shared between Standard and Scientific (one CalcEngine instance) and
  separate for Programmer (Windows behaviour).
- History (Standard and Scientific share it): `history` QVariantList of
  `{expression: "5 + 3 =", result: "8"}`, newest first; `recallHistory(index)`
  puts that entry's expression and result back on screen (Windows behaviour);
  `clearHistory()`, `deleteHistory(index)`. Programmer has no history.
  Since 0.6.2 finished notepad lines come in too (`addNotepadEntry`); an
  entry whose result has a unit ("18.5 L") has `recallable: false`: it goes
  back into the notepad only, Scientific shows it greyed out.
- Saved between runs (Session, src/session.*): history and memory of
  CalcEngine, the Programmer memory, the last mode and the converter category,
  in `$XDG_STATE_HOME/calc/session.json` (`~/.local/state/calc/`), version 1,
  numbers exact as MPFR hex (`Real::toExact`). Written atomically at most
  400 ms after a change and on exit, owner-only (0600); an unreadable file or
  one from a newer version is moved to `session.json.broken` and calc starts
  empty. Engines signal `stateChanged()`; `saveState()`/`restoreState()`.
  Only the calc holding `session.json.lock` writes; a second one reads only.
  Exact numbers are written and read with the C numeric locale.
  Since 0.4.0 the file also holds `notepad`: `{text, choices}` (the Standard
  notepad's text and its "this time" answers by line text). A file without it
  (0.3.0) opens an empty notepad; the version number stays 1.
- One calc only (0.4.0): a second start finds `session.json.lock` held, writes
  `raise-request` into the state folder and exits with code 0. The first calc
  watches the folder, removes the file and comes to the front: `show()`,
  `raise()`, `requestActivate()`, and under Hyprland
  `hyprctl dispatch focuswindow pid:<own pid>` (Hyprland ignores activation
  requests by default).
- `copyText()` returns the display value without grouping (QML puts it on the
  clipboard), `paste(text)` accepts a number in the current mode's syntax and
  returns false if it is not one (Windows shows "Invalid input" only in some
  cases; just ignore invalid pastes).

## Standard mode: the notepad (Notepad, FreeText, Qalc; since 0.4.0)

Decided by the user on 14 Nov 2026 (`BEFUND-FREITEXTMODUS.md`, section 11).
Standard is a notepad of calculations above the memory row and the Windows
6 × 4 keypad. Every line is calculated on its own while it is typed and shows
its result on the right, beside the line's first row; all lines stay visible
(the notepad scrolls). Calculation is libqalculate's, linked in.

A line is read in this order (`Notepad::evaluateLine`):
1. A comment from `#` or `//` on is ignored.
2. A label ("Rent: 850", text with a letter and no digit before `:`) is ignored.
3. "name = expression" names the line's result; the name (letters, digits,
   `_`, single spaces, each word starting with a letter) can be used in the
   lines below it, case-insensitively, the latest definition winning. A
   trailing "=" without a name is ignored ("5 + 3 =").
4. Names of earlier lines become references to the exact value (with units).
   A name whose line has no result makes the using line an error.
5. FreeText turns the rest into libqalculate's English (see below). Words it
   does not know are never passed on (libqalculate would split "hallo" into
   ha·L·L·o).
6. Qalc calculates with a 300 ms limit, 40 significant digits, angles in
   degrees, and refuses: any libqalculate error or warning, a result with a
   function or name left in it, an imaginary result ("Invalid input"),
   infinity ("Result is undefined"), division by zero ("Cannot divide by
   zero"), a conversion whose target unit is missing from the result
   ("Cannot convert to m").

States: `empty`, `note` (text without a number: no result, no error), `ok`,
`partial` (the line ends with an operator, "to"/"in", "√" or an open
parenthesis: the complete part is calculated and shown pale), `question`,
`error` (the reason shows under the notepad; the result column shows ⚠ on the
other lines). Results use calc's display format: 16 significant digits, `,`
groups, `.` decimal point, `e+30`.
Since 0.6.2 a result whose units libqalculate cancelled into others (7.4 L /
100 km × 250 km = 0.0185 m³), or a sum left in two units of one kind (500 mL
+ 1 L), comes back in the first unit typed of the result's kind: "18.5 L",
"1.5 L". Without such a unit the earlier rule holds (the optimal unit).
Since 0.6.3 the unit keeps a typed prefix: the largest one that leaves the
number at 1 or more (100 km/h × 2.5 h + 50 km = "300 km", not "300,000 m";
500 mL + 1 L stays "1.5 L").

Under the notepad, for the line with the cursor: "read as: …" (libqalculate's
reading with full unit names, references shown by their names), the error
message, or the question. Remembered answers that decided the line show as a
small button at the right; clicking it takes the answer back.

FreeText (German and English):
- Numbers: `,` or `.` as decimal sign; both together means the last one is the
  decimal sign ("1.234,56", "1,234.56"); several equal separators in groups of
  three are thousands ("1.000.000"). One separator before exactly three digits
  with 1–3 digits before it ("1,000", "12.500", not "0,500") is ambiguous:
  calc asks (keys `comma3`, `dot3`).
- Asked about as well: "Pfund"/"pfd" (`pfund`: pound 453.59 g or German 500 g,
  a unit `pfund_de` calc adds to libqalculate) and kb/mb/gb/tb in lower or
  mixed case (`bits:kb` …: bytes or bits; kB, KB, MB, GB, TB are bytes).
- Conversion: the last of "in", "nach", "zu", "als", "to", "into", "as", "→",
  "->" that is followed only by units; "in" right after a number is the inch.
- Operators: plus/und, minus/weniger, mal/x (only between values), durch,
  geteilt durch, hoch, pro (division), "im Quadrat"/"zum Quadrat", "²", "³",
  "Wurzel (aus|von)", "Kubikwurzel", "19 % von 340" (share), "340 + 19 %"
  (libqalculate's percent increase), ":" and "÷".
- Units: German and English names and the usual symbols (lists in
  `freetext.cpp`); every English name is checked against libqalculate in the
  tests. Watt-hours become watt × hour (libqalculate has no "kWh" symbol).
- Currencies (since 0.5.0, the converter's rate table, see "Exchange rates"):
  € $ £ ¥, ISO codes in upper case for every currency the table has ("AFN"),
  in lower case only where the code is no word ("all", "top", "mad", "try",
  "cup" stay unknown), and German/English names ("Euro", "Dollar",
  "US-Dollar", "Franken", "Schweizer Franken", "Pfund Sterling", "Yen",
  "Bitcoin", "Cent"/"ct" = euro cent …, list in `freetext.cpp`). "Pfund" asks
  between pound, German Pfund and pound sterling. A currency without a rate
  is an error ("No exchange rate for “Franken”"). Money is shown like the
  converter shows it (the currency's minor units). Every currency result
  carries the date of its rates: pale next to the result ("Nov 13"), and in
  the "read as" line "ECB rates of Nov 13, 2026" ("ECB and market rates of
  …" when both sources are involved, then the older date); the old fixed
  euro currencies ("100 DEM in EUR") say "fixed euro rate". libqalculate's
  warning about old rates refuses nothing; the age is in the date.

Answers: "this time" holds for that line (by its text, saved in the session);
"always" holds for every line and is kept in
`$XDG_CONFIG_HOME/calc/settings.json` (`freetext.always`, 0600).

The keys write into the line with the cursor (`Notepad::applyKey`, one
undoable edit): digits and "." as typed; + − × ÷ with spaces; % appended;
⌫ deletes a character or a whole spaced operator; CE empties the line; C
empties the notepad (Ctrl+Z brings it back); = starts a new line below; ±,
1/x, x², √x work on what the line calculates (after a name or label):
"−850", "1 ÷ (…)", "(…)²", "√(…)", a single number or name without parentheses.

Memory and history (preliminary, to be revisited after the user tried it):
MS, M+, M− take the result of the line with the cursor (only a number
without unit; the keys are disabled otherwise), MR and a click in the memory
list put the value at the cursor, MC clears. Since 0.6.2 a line that was
typed in goes into the history when the cursor leaves it with a result (also
by Enter or "="); only moving through lines adds nothing, the same entry as
the newest is not added twice, an AI line comes in once the answer is there.
A click on a history entry puts its result at the cursor. The keyboard belongs to the notepad's text in this mode; Ctrl+C/V
copy and paste text; F1 opens help ("?" is typed).

The Windows immediate-execution engine (CalcEngine with `scientific = false`)
is still built and tested but no longer shown.

## Scientific mode (CalcEngine, `scientific = true`)

Same engine with precedence (×÷ before +−, xʸ highest, mod with ×÷), open/close
parentheses (`(`, `)`, `openParens` int property, Windows shows the count on
the `(` key), 32 digits, and these extra commands:

`cube`, `cuberoot`, `pow` (xʸ, binary), `root` (ʸ√x, binary), `pow10` (10ˣ),
`pow2` (2ˣ), `log`, `ln`, `exp` (eˣ), `logy` (logᵧx, binary: x logbase y),
`abs`, `fact` (n!), `pi`, `e`, `mod` (binary), `rand`, `floor`, `ceil`,
`dms` (→dms), `degrees` (→deg), `F-E` (toggle scientific notation display),
`EE` (Windows "exp" key: enter an exponent, `1 EE 3` = 1000; shows `1.e+3`
while typing), `sin cos tan sec csc cot`, inverses `asin acos atan asec acsc
acot`, hyperbolic `sinh cosh tanh sech csch coth`, inverse hyperbolic `asinh
… acoth`, `angle` (cycles DEG → RAD → GRAD; property `angleUnit` "DEG"/"RAD"/"GRAD").
Trig in degrees must give exact values at multiples of 90° (sin 180 = 0,
cos 90 = 0, tan 45 = 1, tan 90 = "Invalid input").

## Programmer mode (ProgrammerEngine)

64-bit two's-complement integers with a word size (`wordSize` 64/32/16/8,
QWORD/DWORD/WORD/BYTE; Windows cycles on click). Values are truncated
(sign-extended) to the word size. `radix` 16/10/8/2 picks the input base;
digits not valid in it are in `disabledCommands`. Properties `hex`, `dec`,
`oct`, `bin` (grouped: hex/bin in groups of 4 with spaces, dec with commas,
oct in groups of 3) are always all visible. `bits` (QVariantList of
`wordSize` bools, index 0 = least significant) for the bit-toggling keypad,
`toggleBit(int)`. Precedence like Windows programmer mode. Commands: digits
`0`–`9`, `A`–`F`, `+ - * /` (integer division truncating toward zero), `mod`
(the % key), `and or xor not nand nor`, `lsh rsh` (Windows: Lsh/Rsh, binary
operators: `5 lsh 2 =` → 20), `negate`, `(`, `)`, `CE`, `C`, `back`, `=`.
`shiftMode`: "arithmetic" (default), "logical", "rotate" (circular),
"rotatecarry" (rotate through carry; RoL/RoR become unary in rotate modes as
in Windows — check source). Division by zero → "Cannot divide by zero".
Memory as above (own list). Keyboard: hex letters a–f when radix 16, `&` and
`|` and `^` and `~`, `<` `>` for shifts, `%` mod, F2–F5? (check Windows:
F5 hex, F6 dec, F7 oct, F8 bin; F12 QWORD, F2 DWORD, F3 WORD, F4 BYTE).

## Converter (Converter)

Categories, in Windows order: Currency, Volume, Length, Weight and mass,
Temperature, Energy, Area, Speed, Time, Power, Data, Pressure, Angle. Units
and factors as in Windows's UnitConverterDataLoader (use its unit names in
English, its default from/to pair per category, and exact definitions:
1 in = 2.54 cm, 1 lb = 0.45359237 kg, 1 US gal = 3.785411784 L, …).
State: `category`, `fromUnit`, `toUnit` (indices or ids), `fromValue`,
`toValue` (display strings), `activeField` (0 = top, 1 = bottom; the user types
into the active field, the other one shows the conversion, like Windows),
`press(command)` for `0`–`9`, `.`, `back`, `CE`, `negate` (only where negative
values make sense: Temperature), `swap()`. `suggestions`: QVariantList of up to
3 "About equal to" strings in other units, like Windows. Data uses decimal
(kB = 1000 B) and binary (KiB) units as Windows does.

Currency: every currency of the shared rate table (see "Exchange rates")
that libqalculate does not mark "(obsolete)", about 150, sorted by name;
amounts rounded to ISO 4217 minor units (JPY 0, KWD 3, else 2), Bitcoin 8,
precious metals 6. Properties `ratesDate` ("Updated Nov 11, 2026", the older
date of the two currencies shown), `ratesStatus` ("" or a short note like
"Offline — showing rates from Nov 11, 2026" or "No exchange rates yet — check
the connection"). Never silently show nothing. Default pair EUR → USD.

## Exchange rates (RateTable; since 0.5.0)

One table for the converter and the notepad (`src/ratetable.*`), so both
calculate with the same numbers. Two sources, both "units per 1 EUR", plain
GET requests with the user agent "calc", no cookies, redirects only within
the same host:
- ECB reference rates, `https://api.frankfurter.dev/v1/latest?base=EUR`
  (about 30 currencies); they win wherever both sources know a currency.
- Market rates, `https://cdn.jsdelivr.net/npm/@fawazahmed0/currency-api@latest/v1/currencies/eur.json`
  (the source libqalculate itself uses), limited to the currencies
  libqalculate knows; Bitcoin comes from here too.

These two are the only addresses calc contacts. Each answer is cached in
`$XDG_STATE_HOME/calc` (`rates.json`, the file 0.4.0 wrote, and
`rates-market.json`) with its download time; a source is fetched at start
and when Currency is opened if its cache is older than 24 h, and checked
hourly while calc runs. A broken answer changes nothing and is not cached.
Without any cache the rates that ship with libqalculate
(`/usr/share/qalculate`) stand in with their own date, and the converter
says "Offline — showing rates from …".

After every change the table writes libqalculate's rate files into
`$XDG_STATE_HOME/calc/qalculate` (`QALCULATE_USER_DIR`; calc never reads
`~/.local/share/qalculate`, so Qalculate!'s own files have no effect),
libqalculate loads them (it never fetches anything itself), and the notepad
and the converter recalculate at once.

## AI fallback (aihelper, Notepad; since 0.6.0)

A notepad line calc does not understand ("not understood") can be rewritten
by a small language model into a line calc understands. The model never
calculates; calc calculates its line like a typed one.

- **When:** only for lines whose own result is "not understood", and only
  once the cursor has left the line (Enter or moving away). While the cursor
  is on it the line shows "not understood … · leave the line to ask the AI"
  and nothing goes out. The editor hands text and cursor over together
  (`Notepad::edit`), so a sentence that Enter, a joined line or a paste moves
  onto the cursor line is never asked about; a queued question is checked
  again just before it is sent (the line still there, same wording, not the
  cursor line) and dropped otherwise. Switch: Settings → AI for sentences (settings.json
  `ai.enabled`, on by default; `ai.model` may name another model).
- **What goes out:** the line's expression part with every number FreeText
  reads replaced by N1, N2, … (`Ai::mask`), plus the names of earlier lines
  the line uses (never their values). A line with a digit FreeText does not
  read as a number ("A4711", "Q3", "hunter2", "１２３", a name like
  "Konto2", a typed "N7") is not sent at all (`Ai::clean`): "not sent to the
  AI: digits calc cannot hide". Only to
  `https://openrouter.ai/api/v1/chat/completions`, user agent "calc", no
  cookies, no redirects, with `provider.only` set to the allowed providers
  (`Ai::allowedProviders()`: none with seat, parent or servers in China, none
  with unknown server locations; sources in `tools/ai-bench/providers.json`),
  `allow_fallbacks: false`, `require_parameters: true` and a strict JSON
  schema `{understood, expression}`. Time limit 8 s.
- **Checks before calculating:** the answer must be the agreed JSON; every
  placeholder must be used and no other (`Ai::unmask`); numbers of the
  model's own are read the way FreeText reads them and must each be one of
  the constants 0.5, 1–10, 12, 24, 30, 52, 60, 100, 365, 1000, 1024, 3600
  ("4e6", "3,7", ".37", "N1.5", "3 7", digits in words are refused); a
  percent divided by 100 twice and money divided by "1 year" are refused; the line with the numbers put back must be read by
  FreeText and libqalculate like a typed one (unknown words are refused as
  always), and only a complete reading counts ("ok", never "partial"). The
  typed line's "this time" answers apply to the AI's line. Anything else
  leaves the line "not understood" with a reason; a wrong number is never
  shown for a failed check.
- **On screen:** the result as usual; the info bar says "AI read as: …" in
  the accent colour, and the button "AI ✓" puts calc's own line in place of
  the sentence (one undo step per removal and insertion). While asking, the
  result column shows "…" and the info bar "asking the AI…".
  Since 0.6.1 the result column also shows, wherever the cursor is, what the
  AI made of each line, smaller and pale, left of the result: "AI 240 EUR *
  19% =" for a line it read, otherwise a short note ("asking the AI",
  "AI: no calculation", "not sent to the AI", "AI reading failed", "AI error",
  "AI took too long", "no AI key"). A narrow column shortens it in the middle.
  Since 0.6.2 these notes widen the result column to a third of the notepad
  at most (a plain result may still take 45 %; since 0.6.4 always a third), so the sentences keep their
  room; a shortened note shows in full on hover. Numbers are never elided.
  Since 0.6.4 the result column is a fixed third of the notepad (by click);
  it no longer follows what is in it. A result too wide for it is written
  smaller. (A column following the results rewrapped the line being typed
  whenever its result came, went or widened.) The cursor bar is drawn from
  positionToRectangle(cursorPosition), asked again whenever the text may
  rewrap: Qt's TextEdit does not signal a new cursorRectangle after a
  rewrap, and the style's cursor stayed behind until the next key.
- **Failures:** no key, key not accepted, offline, OpenRouter limit (402),
  too slow, a broken answer, no provider list: the line stays "not understood (reason)"; the
  same wording is not asked again in this session. The rest of calc is never
  affected.
- **Cache:** answers by masked wording (and names) in
  `$XDG_STATE_HOME/calc/ai-cache.json` (owner only, at most 2000 entries,
  dropped when the model changes); "19 % MwSt auf 240" and "7 % MwSt auf 300"
  share one answer. The file holds no typed numbers.
- **Key:** in the keyring with the attributes app=calc key=openrouter
  (`secret-tool store --label='Calc OpenRouter key' app calc key openrouter`
  stores the same), entered in the settings dialog (hidden field), never in
  a file, never shown. Enter in the empty field does nothing; only "Remove
  key" removes it (`Notepad::removeAiKey`). After "too many requests" (429)
  calc tries once more after a second, only for that same request.
- **Measuring models:** `calc --ai-verify-list tests/ai/sentences.tsv`
  checks that every expected calculation of the test list works;
  `tools/ai-bench/bench.sh ROUND` runs `calc --ai-bench` for each model of
  `tools/ai-bench/models-ROUND.txt`; `tools/ai-bench/summarize.py` sums up
  hits, wrong results, declines, latency and cost;
  `calc --ai-rejudge FILE.jsonl` judges measured answers again with today's
  checks (nothing goes out); `tools/ai-bench/analyze.py` sorts the misses by
  cause and works out combinations of models from the measured answers.
- **The form (round 5, `Ai::Options::Convert`):** instead of writing the
  line, the model fills `{understood, expression, from, to}` under a strict
  schema whose `from` and `to` are enums of `Ai::convertUnits()` (calc's
  units, the converter's currencies and BTC, prices per unit in EUR, USD,
  GBP and CHF). `Ai::assemble` puts it together as "(expression) from to
  to"; the expression may hold only placeholders, constants, names of
  earlier lines and the functions and constants listed above, so a unit
  there, a unit outside the list or "to" with nothing to convert is refused
  with a reason. The assembled line then goes through the same checks as
  above. One request per line; the model never sees a result.
  `calc --ai-bench … --form convert` measures it; a models file with the line
  `#form: convert` (`tools/ai-bench/models-round5.txt`) makes `bench.sh` do
  so. `tests/ai/convert-forms.tsv` writes every expected calculation of the
  test list as a form.

## Date calculation (DateCalc)

Two modes like Windows: "Difference between dates" and "Add or subtract days".
`difference(QDate from, QDate to)` → `{text: "1 year, 2 months, 1 week, 3 days",
days: "441 days", same: bool}` ("Same dates" when equal; negative order is
swapped). `add(QDate from, bool subtract, int years, int months, int days)` →
QDate (month arithmetic clamps to the month's last day, like Windows). Long
date text via `formatDate(QDate)` → "Thursday, November 12, 2026".

## Keyboard map (Windows Calculator)

Standard/Scientific: digits, `.`/`,`, `+ - * /`, Enter/Return/`=` equals,
Esc → `C`, Delete → `CE`, Backspace → `back`, F9 → `negate`, `R` → `inverse`,
`@` → `sqrt`, `Q` → `square`, `%` → `%`; Scientific adds `(` `)`, `^`/`Y` →
`pow`, `#` → `cube`, `!` → `fact`, `S`/`O`/`T` → sin/cos/tan (Shift for the
inverse, Ctrl for hyperbolic — check source), `N` → `ln`, `L` → `log`,
`P` → `pi`, `M` → `dms`, `V` → `F-E`, `X` → `EE`, `E` → `exp`? (check source),
`|` → `abs`? , F3/F4/F5 → DEG/RAD/GRAD. Memory: Ctrl+M MS, Ctrl+P M+,
Ctrl+Q M−, Ctrl+R MR, Ctrl+L MC. Ctrl+H toggles the history pane,
Ctrl+Shift+D clears history. Ctrl+C copy, Ctrl+V paste.
Alt+1 Standard, Alt+2 Scientific, Alt+3 Programmer, Alt+4 Date calculation
(Windows has Graphing on Alt+3 — we skip graphing, so Programmer = Alt+3,
Date = Alt+4), Alt+5 Converter? (not in Windows; fine). F1 or `?` shows the
shortcut overlay. There is no Q-to-quit (Q is x² in Windows); Omarchy closes
windows with Super+W.

## Look (UI agent)

Windows 11 Calculator layout, drawn in Omarchy's style: background
`theme.background`, text `theme.foreground`, font `theme.fontFamily`
(JetBrains Mono via fontconfig), keys like Omarchy shell controls
(fill `theme.controlColor` at `theme.normalFillAlpha`, 1px border
`theme.borderColor` at `theme.normalBorderAlpha`, hover/pressed alphas from
the theme), digit keys slightly stronger fill than function keys, `=` in
`theme.accent` with `theme.accentForeground` text, corner radius
`theme.radius` (sharp by default). Hamburger button top-left opens the
navigation pane with the "Calculator" and "Converter" sections; the mode
title next to it; history/memory pane on the right when the window is wide
(≥ 640 px), behind a history button when narrow. The display number shrinks
its font to fit instead of eliding. Minimum window 320 × 500.
Wheel (FastWheel.qml, since 0.6.2 also history, memory and notepad): a
touchpad step counts four times, a mouse wheel notch moves three rows.

## Corrections (13 Nov 2026)

- Small numbers: the first version of this spec said Windows switches to e-notation after two
  zeros behind the point (0.0001 → 1e-4). That was wrong. ratpak keeps plain notation while the
  leading zeros plus the significant digits fit the precision (0.0001 stays, 1 ÷ 3000 gives
  3.333333333333333e-4). CalcEngine implements the ratpak rule; Real::format keeps the simpler
  rule for its other callers.
- Converter results keep up to 16 significant digits (Windows rounds to max(7, typed digits)), and
  millimetres of mercury use the NIST value 133.322387415 Pa. Both are intentional.
