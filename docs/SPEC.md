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
src/converter.{h,cpp}    Unit converter (12 categories) + currency (ECB rates).
src/datecalc.{h,cpp}     Date calculation.
src/main.cpp             Wiring: context properties theme, translator, calc,
                         programmer, converter, datecalc.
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
- Saved between runs (Session, src/session.*): history and memory of
  CalcEngine, the Programmer memory, the last mode and the converter category,
  in `$XDG_STATE_HOME/calc/session.json` (`~/.local/state/calc/`), version 1,
  numbers exact as MPFR hex (`Real::toExact`). Written atomically at most
  400 ms after a change and on exit, owner-only (0600); an unreadable file or
  one from a newer version is moved to `session.json.broken` and calc starts
  empty. Engines signal `stateChanged()`; `saveState()`/`restoreState()`.
  Only the calc holding `session.json.lock` writes; a second one reads only.
  Exact numbers are written and read with the C numeric locale.
- `copyText()` returns the display value without grouping (QML puts it on the
  clipboard), `paste(text)` accepts a number in the current mode's syntax and
  returns false if it is not one (Windows shows "Invalid input" only in some
  cases; just ignore invalid pastes).

## Standard mode (CalcEngine, `scientific = false`)

Immediate execution, no precedence: `2 + 3 × 4 =` → 20 (the expression line
shows `2 + 3 ×` after pressing ×, with the running result 5 in the display).
Keys and commands:

| Key face | command | notes |
|---|---|---|
| 0–9 . | `0`…`9`, `.` | |
| + − × ÷ | `+ - * /` | pressing another operator right after one replaces it |
| = | `=` | repeated `=` repeats the last operation with the last operand (`2 + 3 = = =` → 11) |
| % | `%` | Windows rules: with a pending + or −, x% means accumulator × x / 100 (`200 + 10 %` → 20, then `=` → 220); with × or ÷ it means x / 100; with nothing pending it gives 0 (check source: `0` in Windows 10/11 standard) |
| CE | `CE` | clears the current entry only |
| C | `C` | clears everything (not memory, not history) |
| ⌫ | `back` | deletes the last typed digit; does nothing on a result |
| ± | `negate` | on a typed entry toggles the sign of the entry; on a result shows `negate(x)` in the expression |
| 1/x | `inverse` | `1/(x)` |
| x² | `square` | `sqr(x)` |
| √x | `sqrt` | `√(x)` |

Unary functions apply to the current value immediately and show nested
notation when chained (`sqr(sqr(3))`).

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

Currency: ECB reference rates from `https://api.frankfurter.dev/v1/latest?base=EUR`
(no key needed), cached in `$XDG_STATE_HOME/calc/rates.json`
(`~/.local/state/calc/rates.json`; the constructor takes the cache directory
and URL so tests use a temp dir and a local file). Fetch at start when the
cache is older than 24 h; `refreshRates()` on demand. Properties
`ratesDate` ("Updated 11 Nov 2026" style, from the ECB date),
`ratesStatus` ("" or a short error like "Offline — showing rates from 11 Nov 2026"
or "No exchange rates yet — check the connection"). Never silently show
nothing. Default pair EUR → USD.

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

## Corrections (13 Nov 2026)

- Small numbers: the first version of this spec said Windows switches to e-notation after two
  zeros behind the point (0.0001 → 1e-4). That was wrong. ratpak keeps plain notation while the
  leading zeros plus the significant digits fit the precision (0.0001 stays, 1 ÷ 3000 gives
  3.333333333333333e-4). CalcEngine implements the ratpak rule; Real::format keeps the simpler
  rule for its other callers.
- Converter results keep up to 16 significant digits (Windows rounds to max(7, typed digits)), and
  millimetres of mercury use the NIST value 133.322387415 Pa. Both are intentional.
