# calc — specification

calc is an Omarchy desktop calculator modelled on the **Windows 11 Calculator**
(microsoft/calculator, MIT, open source), built the way Omarchy's own apps are
built (C++17 + Qt Quick 6.12, qmake6, one binary, Material style, follows the
Omarchy theme live). Graphing mode is out of scope. All UI text is English.
This spec describes calc 0.17.0.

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
src/numbertext.h         NumberText::plain: reads a pasted number (Scientific, Standard, Converter).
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
src/finance.{h,cpp}      Finance: compound interest, loan payment, savings plan,
                         straight-line depreciation (FinancePage.qml, FinanceField.qml).
src/notepad.{h,cpp}      Standard mode since 0.4.0: the notepad of calculations
                         (lines, names, questions, what the keys do).
src/notepadexport.{h,cpp} The notepad with its results as text, Markdown or CSV (0.10.0).
src/notepadimport.{h,cpp} A text or Markdown file read back as notepad lines (0.13.0, E15).
src/notepadtemplates.{h,cpp} The formula templates of "Insert template …" (0.13.0, E14).
src/notepaddates.{h,cpp} Date arithmetic in the notepad (0.13.0, E16).
src/tls.{h,cpp}          The system's certificates, read in another thread before the
                         first https request (0.17.0).
src/quickeval.{h,cpp}    calc --eval and calc --quick, without a window (0.13.0, E17).
src/freetext.{h,cpp}     Reads German and English input into libqalculate's
                         English: numbers, conversion words, units, operators.
src/qalc.{h,cpp}         The bridge to libqalculate (linked in, GPL-2.0-or-later).
src/session.{h,cpp}      What survives closing calc; the single-window lock;
                         a further window that keeps nothing (0.12.0).
src/sheetlist.{h,cpp}    The sheets of one mode other than Standard, each a
                         list of finished calculations, and their exports (0.12.0).
src/modesheets.{h,cpp}   One SheetList per mode and the converter's list;
                         fills them from the engines and the pages (0.12.0).
src/SheetBar.qml, src/SheetTape.qml
                         The tabs and "⋯" menu above a mode's page, and the
                         list of the sheet shown (0.12.0).
src/keepontop.{h,cpp}    "Keep on top" (0.8.0): hyprctl on Hyprland, the window hint on X11.
src/main.cpp             Wiring: context properties theme, translator, calc,
                         programmer, converter, datecalc, finance, session,
                         notepad, keepOnTop; the version (`Version`), `--version`,
                         signals.
src/SimplePage.qml       Simple mode (0.11.0): the 6 × 4 keypad on the engine with
                         `scientific = false`.
src/*.qml                The window (UI agent).
tests/test_<module>.cpp  One Qt Test class per module, registered with CALC_TEST.
tests/test_ui.cpp        Drives the real QML offscreen (UI agent).
tests/test_ui_finance.cpp, tests/test_ui_simple.cpp
                         The same for Finance and Simple, each in a window of
                         its own that opens in that mode.
tests/uiwindow.h         What the three UI test classes share (0.11.1): the
                         window built as main() builds it, and the helpers
                         that click and type.
tests/test_ui_probe.cpp  The UI probe (0.11.2): plays a script against the
                         real window offscreen and prints what it shows
                         (`bin/ui-probe script.txt`; the instructions are
                         listed at the top of the file). The scripts in
                         tools/ui-probe/ walk through what a version changed.
tools/probe/             calc-probe: the engines on the command line, for checks.
bin/package              Builds the Arch package (pkgbuild/) from a `git archive`
                         of the committed state (since 0.8.0); bin/install runs
                         it with `-si`. The version comes from the committed
                         pkgbuild/PKGBUILD, and an uncommitted change to that
                         file stops it. Other uncommitted changes and new
                         files are not in the package; it warns about them.
                         makepkg runs with `--cleanbuild`.
```

C++ owns all logic and all text that depends on state (error messages, the
expression line, formatted numbers). QML owns layout and interaction only.
Every engine is a `QObject` with `Q_PROPERTY … NOTIFY` for state and
`Q_INVOKABLE` for actions. User-visible strings in C++ go through `tr()`.

Numbers: always `Real` (src/real.h) for Standard, Scientific and Converter,
never `double` for arithmetic. `Real` is binary floating point (MPFR, 256
bits, about 77 significant decimal digits); a typed 0.1 is held as the
nearest binary value and stands for the decimal that was typed. Display
strings use `Real::format(maxDigits, scientific)` and then add digit grouping
in the engine (`,` every three integer digits, `.` decimal point; English
format like the UI). Standard shows 16 significant digits, Scientific 32.
While the user is typing a number, the display shows exactly what was typed
(with grouping), e.g. "0.000" stays "0.000"; Windows limits typed input to 16
digits (Standard) / 32 (Scientific). `+` and `−` snap their result to the
largest operand (`Real::snapped`: anything below that × 10⁻⁶⁰ is 0), so
0.1 + 0.2 = 0.3 and √2² − 2 = 0. mod, floor, ceil and n! read their operands
through `Real::denoised` / `Real::decimalRemainder` (see "Scientific mode").

Keyboard: each engine has `Q_INVOKABLE bool handleKey(int key, const QString
&text, int modifiers)` that maps a key press to a command (Windows Calculator
shortcuts, see "Keyboard map") and returns true when it consumed the key. QML
forwards every key press from one root handler; this keeps the mapping
testable in C++. Accept both `.` and `,` as the decimal point (German
keyboards' numpad has `,`). Accept numpad keys (Qt::KeypadModifier) the same
as main-row keys. Both Return and Enter mean `=`.

## Shared engine conventions

- `press(const QString &command)` performs one key. Unknown commands are ignored.
- `display` (QString): the main number line, grouped, or an error text.
- `expression` (QString): the small line above it, e.g. `5 + sqr(3) =`.
  Operators shown as `+ − × ÷` with spaces; functions in Windows's notation:
  `sqr(x)`, `cube(x)`, `√(x)`, `cuberoot(x)`, `1/(x)`, `negate(x)`, `fact(x)`.
  Trigonometric functions carry the angle unit as Windows writes it:
  `sin₀(30)` in DEG, `sinᵣ(30)` in RAD, `sin₉(30)` in GRAD; hyperbolic ones
  have none (`sinh(30)`).
- `error` (bool): the display shows an error message. While in error, all
  keys except digits, `C`, `CE`, `back`, `=` and mode changes are disabled
  (Windows greys them out; the memory keys too); QML greys keys whose
  command is in `disabledCommands` (QStringList property). The next digit
  starts fresh; `=` clears the error to 0 (`commandsEnabledInError`).
- Error texts (exactly): "Cannot divide by zero", "Result is undefined"
  (0 ÷ 0), "Invalid input" (√ of negative, log of ≤0, tan(90°), etc.),
  "Overflow" (a result at or beyond 1e+10000, or below 1e−9999: Windows's
  display allows at most four exponent digits, `CalcEngine::isNumberInvalid`;
  the same in Standard and Scientific).
- Memory: `memory` (QVariantList of display strings, newest first, like
  Windows) plus `memoryAction(command, index)` with commands `MC`, `MR`, `M+`,
  `M-`, `MS`; index −1 means the whole memory / newest item (MC clears all,
  MR recalls newest, M+ / M- add to the newest, creating it if memory is
  empty, MS stores a new item at the top). Index ≥ 0 targets one item
  (per-item MC removes it, M+ / M- change it, MR recalls it). Memory is
  shared between Standard and Scientific (one CalcEngine instance) and
  separate for Programmer (Windows behaviour). While nothing is stored MC
  does nothing, by Ctrl+L either: a number being typed goes on.
- History (Standard and Scientific share it): `history` QVariantList of
  `{expression: "5 + 3 =", result: "8"}`, newest first; `recallHistory(index)`
  puts that entry's expression and result back on screen (Windows behaviour);
  `clearHistory()`, `deleteHistory(index)`. Programmer has no history.
  Since 0.6.2 finished notepad lines come in too (`addNotepadEntry`); an
  entry whose result has a unit ("18.5 L") has `recallable: false`: it goes
  back into the notepad only, Scientific shows it greyed out.
  Since 0.7.0 a single entry can be deleted: a small trash button shows on
  the entry under the mouse, and a right-click on an entry offers "Delete".
  Neither recalls the entry; both work on entries Scientific cannot recall.
  A finished run of functions ("√(9)") becomes an entry with its own value
  when the next number starts (typed, pasted, CE, MR, π), and the expression
  line above that number is empty.
  The list keeps its scroll position, Delete removes only the entry that was
  right-clicked, and the menu closes by itself if the history changes while
  it is open.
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
  (0.3.0) opens an empty notepad; the version number stays 1. Since the
  sheets (G154) the file is version 2 and `notepad` holds every sheet (see
  "Sheets"); version 1 files are still read. Since 0.12.0 it is version 3
  with `sheets` (the other modes' sheets and the converter's list, see
  "Sheets in the other modes"); version 2 files open with one empty
  "Sheet 1" in each mode. A restored
  value is the stored value exactly, and Scientific's rules depend on that
  value alone (see "Scientific mode"), so nothing changes with a restart.
  Since 0.11.1 the window's mode is the session's (`readonly property string
  mode: session.mode` in `src/Main.qml`; `setMode()` writes the session), so
  calc builds the page of the mode it was closed in and no other at start;
  before, it built the notepad first and threw it away
  (`opensInSavedMode`, `opensInSavedFinanceMode`, `opensInSavedSimpleMode`).
- One calc only (0.4.0): a second start finds `session.json.lock` held, writes
  `raise-request` into the state folder and exits with code 0. The first calc
  watches the folder, removes the file and comes to the front: `show()`,
  `raise()`, `requestActivate()`, and under Hyprland a focus request for
  its own window (Hyprland ignores activation requests by default). Since
  0.8.0 that is one `hyprctl --batch` call with the focus in both of
  Hyprland's languages, `dispatch hl.dsp.focus({ window = "pid:<own pid>"
  })` for a hyprland.lua and `dispatch focuswindow pid:<own pid>` for a
  hyprland.conf (Hyprland answers the one it does not take with an error);
  0.7.0 sent only the second. Hyprland counts as running only when
  `HYPRLAND_INSTANCE_SIGNATURE` is set and not empty. Since 0.7.0 a lock left by a calc that no longer runs
  never blocks the start, even when it was written under another hostname; a
  lock held by a running calc is never taken (also one on another machine
  sharing the home folder, as long as the share supports file locking; on
  NFS without locking it can be). Since 0.17.0 a second start looks for that
  lock before it loads anything (`Session::runningInstance`).
- The start (0.17.0): libqalculate's definitions load in another thread while
  the window is prepared (`Qalc::loadAhead`; whoever needs them earlier
  waits), the QML is in the program as byte code, and the help, the
  navigation pane, the bit keypad, the calendars and the history and memory
  lists are built when they are first shown.
- Further windows (0.12.0, G214): `calc --new-window` (Super+Calculator in
  Hyprland) opens a window beside a running calc, also a third or more. It
  starts in Standard with nothing in it, reads no `session.json`, takes no
  lock, writes nothing, never asks another calc to come forward and is not
  asked itself (`Session::Kind::Scratch`). Its title is "Calc (scratch)",
  its Wayland app_id `calc-scratch`, and the top bar says "not saved", so
  the Calculator key's rule that focuses a window with class or title
  "calc" still finds the first window. The settings (the AI, the "always"
  answers) and the rate cache are not part of the session and are the same
  there. It prints "calc: a further window (--new-window): it starts empty
  and is not saved".
- Without a window (0.13.0, E17, G234): `calc --eval <text>` and
  `calc --quick` (`src/quickeval.cpp`), handled before the GUI starts. The
  text is calculated by a `Notepad` of its own whose settings and AI cache
  live in a temporary folder (no AI, nothing of the window's notepad read),
  with a `RateTable` that is never started and reads a copy of
  `rates.json` and `rates-market.json` from calc's state folder in that
  temporary folder, so libqalculate's rate files are written there and not
  into the state folder. The time limit per line is 3 s. `--eval` prints
  the last line's result and exits 0, or "calc: <why>" on stderr and
  exits 1. `--quick` runs `omarchy menu input Calculate`, then `omarchy
  menu select Result "<text> = <result>" "Copy result" "Calculate again"`;
  a last line with a question (two readings) gives "this can be read two
  ways; calc's notepad asks which is meant" (G236);
  the result row or "Copy result" pipes the result into `wl-copy`. A menu
  that cannot start or crashes gives "calc: cannot show the Omarchy menu
  (<program>)" and exit 1; Esc in the menu ends with exit 0. The time
  limit is put back afterwards. The
  commands can be replaced with `CALC_QUICK_MENU` and `CALC_QUICK_COPY`
  (tests).
- Shared settings (0.12.1, release audit F-019): every save of
  `settings.json` reads the file again and changes only what was changed in
  that window (the switch, one "always" answer); afterwards the window takes
  over what the file says. Before a line goes to the AI, and when the AI
  settings open, the window reads the switch again: a switch turned off in
  another window holds before anything is sent. An unreadable file or a
  switch that is no true or false means off, as at the start; a save of
  something else writes such a switch as off, also when the window was on
  before the file became so (only switching on in the settings turns it
  on). Reading, changing and writing is one step under
  `settings.json.lock` (held for milliseconds), so two windows saving at
  the same moment never write an old state over each other; a window that
  does not get the lock within 2 s saves nothing and shows the save as
  failed.
- A further window keeps its AI answers in memory only; `ai-cache.json` is
  not written there (F-020).
- Unsaved session (0.12.1, F-021): while `session.json` cannot be written
  (`Session::saveFailed`), the top bar shows "not saved" in the error colour
  with a tooltip; closing tries once more and then asks ("Keep open", the
  default for Enter and Esc, or "Close anyway"). Taking the change back
  that could not be saved clears the note too (0.17.0): the file then holds
  what the window shows.
- Rates and further windows (0.12.1, F-022): before an automatic fetch of a
  stale source, the table reads the shared cache again and takes rates that
  another window fetched meanwhile instead of asking the source, unless
  they are of an earlier day than the rates in use.
- Very large currency amounts (0.12.1, F-010): from 1e30 on an amount shows
  in e-notation without the currency's decimals ("1.25e+35 BTC").
- Signals (since 0.7.0): SIGTERM, SIGINT and SIGHUP save and quit (the
  session is written, the lock released), since 0.17.0 also when the session
  cannot be saved: the question of a window closed by hand is not asked, at a
  logout nobody could answer it. A second signal ends calc at once. A signal that was set to be ignored when calc
  started stays ignored (`nohup calc &` survives its terminal; a `calc &`
  started from a script is not ended by Ctrl+C on that script).
- `calc --version` (or `-v`) prints "calc 0.17.0" and exits without opening a
  window or touching the session. The version is named once, in
  `src/main.cpp` (`Version`), and the help (F1) ends with "Calc 0.17.0".
- Settings (`$XDG_CONFIG_HOME/calc/settings.json`, 0600): the "always"
  answers and the AI switch. Saving keeps keys calc does not know. If the
  file cannot be read (not valid JSON, not a JSON object, or a link whose
  target is not there), the AI fallback
  is off for that run and calc says so once on stderr ("cannot read …, the AI
  fallback is off this time"); the file is left as it is until calc next
  saves settings, which first keeps it as `settings.json.broken` (a second
  name for the file) and then replaces it in one step, so a save that fails
  leaves the unreadable file, and the AI off, for the next start. The AI
  switch counts only as `true` or `false`: if `ai` is not an object, or
  `ai.enabled` is present but not a boolean (`"false"` in quotes, 0, null),
  the AI is off for that run with the warning "cannot read the AI switch in
  …, the AI fallback is off this time", and the next save writes
  `"enabled": false` there, keeps every other key and moves nothing aside. A
  missing `ai` or `enabled` (also a key spelt `Enabled`) means on.
  Since 0.8.0 a save that fails (on a full disk, for example) is said in the AI settings dialog under the switch, and
  since 0.8.1 also in the notepad above the info bar ("The settings could not be saved: after a restart your
  choices may be as they were before."), until a later save works; that save writes the switch and the choices.
- `copyText()` returns the display value without grouping (QML puts it on the
  clipboard). `paste(text)` returns false if the text is not one number, and
  the display stays as it was (Windows shows "Invalid input" only in some
  cases; calc just ignores invalid pastes). Standard and Scientific read the
  text through `NumberText::plain` (src/numbertext.h) and then apply the
  Windows length rule: with `.` and `,` both present the last one is the
  decimal sign ("1.234,56" and "1,234.56" are 1234.56); a separator that
  appears several times groups thousands ("1,234,567"); a single one is the
  decimal sign ("1,5" = 1.5, "1,234" = 1.234). A space, no-break space,
  narrow no-break space, thin space or apostrophe (' or ’) between digits is
  grouping only in the whole-number part, only as 1 to 3 digits followed by
  groups of exactly three, and with one separator throughout ("1 234 567",
  "1 234,5", "1'234.50"). A first group that starts with 0 is not
  grouping ("0 123", "00 000", "0.123.456", "0,123,456" are refused; "0",
  "0,5", "0.000" and "0,123" = 0.123 are read as before). A currency sign at either end is ignored ("1 234,5
  €", "$1,234.50"). Anything else is not one number and is refused ("1,23,4",
  "1.2.3", "12 kg", "10 20", "1.5 2", "5'10", two lines, two spreadsheet
  cells). Programmer keeps Windows's integer paste rules; the converter's
  rule is under "Converter".

## Standard mode: the notepad (Notepad, FreeText, Qalc; since 0.4.0)

Decided by the user on 14 Nov 2026 (`BEFUND-FREITEXTMODUS.md`, section 11).
Standard is a notepad of calculations above the memory row and the Windows
6 × 4 keypad. Every line is calculated on its own while it is typed and shows
its result on the right, beside the line's first row; all lines stay visible
(the notepad scrolls). Calculation is libqalculate's, linked in. Only the
lines in view and 30 above and below have a result label (0.13.1, review
F-009, `StandardPage.qml`, `Notepad::linesFrom`): with a label for every
line a key in a sheet of 5,000 lines took about 30 s, with the labels in
view about 0.1 s (measured offscreen, 04.12.2026). A sheet calculates
from the line changed down; each line not changed in what it reads is
taken over from before.

A line is read in this order (`Notepad::evaluateLine`):
1. A comment from `#` or `//` on is ignored.
2. A label ("Rent: 850", text with a letter and no digit before `:`) is ignored.
3. "name = expression" names the line's result (see "Names"). A trailing "="
   is ignored on every line, named or not ("5 + 3 =" and "total = 5 + 3 ="
   are 8); a second "=" ("a = 2 = 3") is an error.
4. Names of earlier lines become references to the exact value (with the
   units the line was typed with). A name whose line has no result makes the
   using line an error.
5. FreeText turns the rest into libqalculate's English (see below). Words it
   does not know are never passed on (libqalculate would split "hallo" into
   ha·L·L·o).
6. Qalc calculates with 40 significant digits, angles in degrees, and a time
   limit of 300 ms for everything libqalculate does for the line
   (calculating, converting and printing). It refuses: any libqalculate
   error or warning, a result with a function or name left in it, and the
   cases under "Errors".

States: `empty`, `note` (text without a number: no result, no error), `ok`,
`partial` (the line ends with an operator, "to"/"in", "√" or an open
parenthesis: the complete part is calculated and shown pale, in the
theme's readable grey `theme.muted`, audit R49), `question`,
`error` (the reason shows under the notepad; the result column shows ⚠ on the
other lines).

### Results

Results use calc's display format: 16 significant digits, `,` groups, `.`
decimal point, `e+30`. Whole numbers with more than 16 digits are shown in
e-notation (10^16 + 1 = "1e+16"); "read as" shows the digits as typed. The
exponent of a unit is never grouped ("km^1000000"), nor is a number's
exponent ("1e−100000"). Every negative result, money included, is written
with the minus sign "−" (U+2212): "−5", "−0.13 €". 0^0 is 1, as in
Scientific mode.

Numeric noise (since 0.7.0): a result smaller than 10⁻²⁰ times the largest
number written in the line is calculated again with 80 digits and shown as 0
when it shrinks by more than 20 orders of magnitude, also when scaled or
carrying a unit: sin 180° = 0, √2 × √2 − 2 = 0, sin(180) × 1e60 = 0,
cos(90) × 10 N = "0 N". An honest tiny result stays and is shown with its
digits (2e−80; sin(180) + 1e−60 = 1e−60), unless it is more than 20 orders
of magnitude below the noise of the first calculation: then it is lost with
the noise and shown as 0 (sin(180) + 1e−95 = 0, while sin(180) + 1e−80 =
1e−80).

Units. For a line without a conversion the notepad shows what 0.6.4 showed:
libqalculate's result, then the first typed unit of the result's kind with
the largest typed prefix that keeps the number at 1 or more, otherwise
libqalculate's own unit. The rules added in 0.7.0 and 0.8.0 replace that
only where the list below says so; where 0.6.4 showed one unit, it stays (1 J / 1 s =
"1 W", 12 V / 0,5 A = "24 Ω", 1000 J / 10 m = "100 N", 24 Wh / 12 V =
"7,200 C").
- Since 0.6.2 a result whose units libqalculate cancelled into others (7.4 L /
  100 km × 250 km), or a sum left in two units of one kind (500 mL + 1 L),
  comes back in the first unit typed of the result's kind: "18.5 L",
  "1.5 L". Since 0.7.0 a line whose units come to one kind is shown in the
  first unit typed of that kind (40 h/Woche × 4 Wochen = "160 h").
- Since 0.6.3 the unit keeps a typed prefix: the largest one that leaves the
  number at 1 or more (100 km/h × 2.5 h + 50 km = "300 km", not
  "300,000 m"). This holds for a sum or difference of one unit typed with
  several prefixes too: 1 kg − 300 g = "700 g", 1 km − 300 m = "700 m",
  500 mL + 1 L = "1.5 L", 2 mg + 3 g = "3.002 g".
- A result in one unit that was typed with one prefix or without one gets
  libqalculate's prefix, as in 0.6.4 (since 0.8.0 again; 0.7.0 kept the
  typed unit, so 0.5 m was "0.5 m"): 0.5 m = "500 mm", 0.25 L = "250 mL",
  5000 m = "5 km", 500 m + 500 m = "1 km", 1 L / 4 = "250 mL", 6000 m² /
  200 cm = "3 km", 5000 bit = "5 kbit", 5000 mAh = "5 Ah". Two exceptions:
  plain grams (typed without a prefix, and no other unit of mass in the
  line) stay grams: 250 g = "250 g", 5000 g = "5,000 g", 0,5 g = "0.5 g",
  800 g + 300 g = "1,100 g"; and a prefix the notepad would not read back
  as the same unit is never chosen: 5000 t = "5,000 t", not "5 kt" (the
  notepad reads "kt" as knots). A unit typed only in a denominator or a
  power keeps libqalculate's prefix, as in 0.6.4: 5 L/m² = "5 mm", 1 m³ /
  2 m² = "500 mm", 1 m/s × 1 h = "3.6 km".
- Among several units no prefix is chosen after units of one kind were
  cancelled (70 kg × 9,81 m/s² × 3 km = "2,060,100 kg·m²/s²"), and base
  units are never gathered into the gray or the sievert (10 m/s × 36 km/h =
  "100 m²/s²"); since 0.17.0 no result is in them: 4,18 kJ/kg = "4.18
  kJ/kg", 500 kcal / 100 g = "5 kcal/g" (0.16.0: "4,180 Gy").
- Units of one kind that appear with two prefixes cancel or add when an
  amount is divided by an amount: 10 kg / 500 g = 20, 40 g / 80 kg =
  0.0005, 4 GB / 2 MB = 2,000, 2.99 €/kg × 500 g = "1.50 €". A rate typed
  as units alone stays as typed: 15 mg/kg = "15 mg/kg". Since 0.17.0 such
  rates of one unit in several prefixes add up in the first one's units:
  3 g/kg + 500 mg/kg = "3.5 g/kg", 3 mL/L + 1 cL/L = "13 mL/L".
- A result is never turned by itself into a unit of the inverse kind:
  1 / (50 Hz) = "0.02 s", 1 / (2 W) = "0.5 W^−1". A conversion typed to
  such a unit is carried out (5 min/km in km/h = "12 km/h").
- Prices per unit in units of one kind add up in the first term's units:
  0,32 €/kWh − 5 ct/kWh = "0.27 €/kWh". Since 0.17.0 also when a unit is
  typed with several prefixes, where the result would otherwise be in units
  or prefixes nobody typed: 300 €/MWh + 5 ct/kWh = "350 €/MWh", 5 kWh/m² +
  300 Wh/m² = "5.3 kWh/m²", 5 MB/s + 300 kB/s = "5.3 MB/s" (500 m/h +
  100 km/h stays "100.5 km/h").
- A quotient of units typed in the line is kept where libqalculate would
  change it (since 0.7.0): 0,32 €/kWh = "0.32 €/kWh", 32 ct/kWh =
  "32 ct/kWh", 6,5 l/100 km = "0.065 L/km", 100 km / 8 L = "12.5 km/L",
  15 kWh/100 km = "0.15 kWh/km"; names keep it too. Other quotients follow
  libqalculate: 3 € / 500 g = "6 €/kg", 1000 W / 230 V = "4.347826086956522
  A"; kW × min and Ah × V stay joules (0,5 kW × 30 min = "900,000 J",
  60 Ah × 12 V = "2,592,000 J").
- Rates multiplied (since 0.17.0): where a typed unit cancels with itself,
  or watts meet hours, and libqalculate has units nobody typed or another
  currency than the line comes to, the units left are shown: 0,30 €/kWh ×
  2 kW = "0.6 €/h", 1000 W/m² × 5 h = "5,000 Wh/m²", 20 €/h × 1,10 $/€ =
  "22 $/h". So also where libqalculate leaves the unit that cancels in the
  place of another: 12 €/h × 40 h/Woche = "480 €/week" (0.6.4 to 0.16.0:
  "2.857142857142857 €/h"), 60 km/h × 2 h/d = "120 km/d".
- An exchange rate typed as money per one unit of another currency is shown
  as typed (since 0.17.0), also times a number and through its name:
  Kurs = 1,10 $/€ = "1.1 $/€" (0.16.0: that rate divided by the table's,
  "0.967"), without a rates date. The name calculates as before (100 € ×
  Kurs = "110 $"). A ratio of two amounts (5 € / 5 $) stays a number.
  Rates turned round or multiplied are a rate as well: 1 / Kurs =
  "0.9090909090909091 €/$" (Kurs ^ −1 too), 1,10 $/€ × 0,90 £/$ = "0.99
  £/€"; a price divided by one is in the other currency, 22 $/h / Kurs =
  "20 €/h" (0.6.4 to 0.16.0: today's rate in it, in $/h). Where no rate
  of two currencies is left (Kurs × Kurs, 1,10 $/€ × 162 ¥/£) the line is
  "not understood", like money times money.
- Watts typed with hours come back in watt-hours with the watt's prefix
  (calc adds a "Wh" unit to libqalculate to show them): 3500 kWh =
  "3,500 kWh", 2 kW × 3 h = "6 kWh", 2 kWh × 0,30 = "0.6 kWh".
  Since 0.8.0 ampere-hours and watt-hours are written as typed, Ah, mAh,
  Wh, kWh and MWh, without a dot, also after a conversion: 3600 J in kWh =
  "0.001 kWh" (0.7.0: "0.001 kW·h"), 3600 J in Wh = "1 Wh", 60 Ah × 12 V
  in Wh = "720 Wh", 5000 mAh × 3,7 V in Wh = "18.5 Wh", 2 mAh × 3 =
  "6 mAh", 2 MWh = "2 MWh".
- Cents (since 0.8.0): a calculated result of 100 ct or more is shown in
  euros: 5 ct × 30 = "1.50 €", 99 ct × 3 = "2.97 €", −5 ct × 30 =
  "−1.50 €", 30 cents per kWh × 300 kWh = "90 €". An amount typed alone
  stays as typed (250 ct = "250 ct", 1500 ct = "1,500 ct"), and so do a
  conversion to cents (1,50 € in ct = "150 ct") and a price per unit
  (150 ct/kWh = "150 ct/kWh", 32 ct/kWh = "32 ct/kWh").
- Temperatures: only a line that is literally one temperature of a scale
  plus or minus kelvin amounts stays in its scale (20 °C + 5 K = "25 °C",
  20 °C + 5 K + 5 K = "30 °C"). Its name holds the kelvins 0.6.4 held
  ("Ts = 20 °C + 5 K" shows 25 °C, "Ts" below is "298.15 K"). Every other
  line is shown as in 0.6.4, lines with names, products or conversions
  included: with Innen = 21 °C, Innen + 2 K = "296.15 K"; 20 °C + 2 × 5 K =
  "303.15 K"; 30 °C − 20 °C + 5 K = "15 K"; (20 °C + 5 K) × 2 = "596.3 K".
  Since 0.8.0 a difference of temperatures is never converted into another
  scale or into kelvins: "A temperature difference cannot be converted to
  …". Without kelvins it stays in the scale it was typed in: 30 °C − 20 °C
  = "10 °C" and 30 °C − 20 °C in °C = "10 °C", but 30 °C − 20 °C in °F and
  30 °C - 20 °C in K are refused (not 50 °F, not 283.15 K). With kelvins
  it is refused onto every scale: 30 °C − 20 °C + 5 K in °C, 300 K − 20 °C
  in °F, and with D = 30 °C − 20 °C + 5 K (shown "15 K") "D in °C" (0.6.4
  and 0.7.0 showed −258.15 °C there). A negative temperature added after
  another one counts as subtracted: 30 °C + (−20 °C) = "10 °C", and in °F
  it is refused like the difference; one that stands first is a
  temperature (−20 °C + 5 K = "−15 °C"). More than one temperature added
  together with kelvins is refused onto a scale with "A sum of
  temperatures cannot be converted to …" (20 °C + 20 °C + 5 K in °C, 2 ×
  20 °C + 5 K in °C); without kelvins such a sum converts (20 °C + 20 °C
  = "40 °C", in °F "104 °F"). With kelvins, a part, multiple or negative
  of a temperature is refused onto a scale too, with "A scaled temperature
  cannot be converted to …" (20 °C / 2 + 5 K in °C, −(20 °C + 5 K) in °C);
  20 °C / 2 alone stays "10 °C". Since 0.8.1 the same sums and parts are
  refused without a conversion and converted to kelvins too, since
  libqalculate counts each temperature from absolute zero (20 °C + 20 °C +
  5 K was "591.3 K", 20 °C / 2 + 5 K "151.575 K", (20 °C + 5 K) × 2
  "596.3 K"): "Temperatures cannot be added together, only kelvins to
  one" and "A scaled temperature cannot be added to kelvins". Beside kelvins only
  temperatures that add up to none (30 °C − 20 °C + 5 K = "15 K"), to one
  (20 °C + 5 K = "25 °C", 2 × 20 °C − 20 °C + 5 K = "298.15 K") or to one
  taken from kelvins (300 K − 20 °C = "6.85 K", also in K) have a value;
  300 K − 2 × 20 °C, −(20 °C) − 5 K and a factor whose units cancel
  (20 °C × (50 cm / 1 m) + 5 K) are refused, and so is any such line
  converted to a target with kelvins in it ("… in K/s"). Whatever shape
  these rules miss is caught by working the line out once more with every
  temperature of the scale read as kelvins: beside kelvins the two may
  differ only by the scale's zero taken none or one time, or taken once
  from kelvins alone; otherwise "Temperatures here would be counted from
  absolute zero: only kelvins can be added to one temperature" (20 °C ×
  50 cm / 1 m + 5 K, 1 h / (20 °C + 20 °C + 5 K), 30 °C + (−20 °C) + 5 K,
  which libqalculate makes 561.3 K). A name holds
  the single temperature its line shows and converts like one: with Innen
  = 21 °C, "Innen in °F" = "69.8 °F" and "Innen in K" = "294.15 K"; with
  Ts = 20 °C + 5 K, "Ts in °F" = "77 °F". Since 0.8.1 a name worked out as
  a difference converts like the difference typed: with D = 30 °C − 20 °C
  (shown "10 °C"), "D in °C" = "10 °C", but "D in °F" and "D in K" are
  refused (0.8.0 showed 50 °F and 283.15 K), and so is "D + 2 K" ("A
  temperature difference cannot be added to kelvins"; it would be counted
  from absolute zero, 285.15 K). Since 0.17.0 such a name multiplied or
  divided beside kelvins counts as its difference in kelvins, like the
  difference typed: D × 100 W/K = "1 kW", D / 5 K = "2". This holds for a
  difference and its multiples only, not for a temperature worked out with
  one (Innen + D). A sum of two scales is refused ("Cannot add °F and °C").
- A conversion is ok only when the result is an amount of exactly the
  target with its powers, or of a whole power of it ((5 kg)² in lb =
  "121.5090226191843 lb²"). "1 m in ft²" and "1 L in m²" are "Cannot
  convert to …". Rates convert to rates of the same kind (5 g/kg in mg/kg =
  "5,000 mg/kg").
- Partial conversions (since 0.8.0): a target of one unit (or a power of
  one) of the kind of exactly one factor of a compound result replaces only
  that factor: 100 km/h in mi = "62.1371192237334 mi/h", 2 €/kg in lb =
  "0.90718474 €/lb", also where libqalculate would land in a power of the
  target: 6.5 L/100 km in mi = "0.10460736 L/mi". A ratio of amounts of
  one kind converts to the ratio of one unit to itself: 5 g/kg in g/g =
  "0.005 g/g", 40 g / 80 kg in g/g = "0.0005 g/g". Still refused: a single
  unit of another kind (1 J in N → "Cannot convert to N") and the unit the
  result already has (300 €/month in € → "Cannot convert to €").
- Unit names in results: year, kcal, cal, kbit, Mbit, mbar, ct (euro cent),
  nmi and Pfund instead of libqalculate's a_j, kcal_th, kilobit, millibar,
  eurocent and pfund_de; since 0.8.0 Ah, mAh, Wh, kWh and MWh (see above).
  "read as" writes every unit by its long name and joined long names as
  words ("nautical mile", "fluid ounce", "US cup").
- The mmHg is the NIST value, 133.322387415 Pa, as in the converter:
  1 mmHg in hPa = "1.33322387415 hPa", 1 atm in mmHg =
  "759.9998917256113 mmHg". There is no Torr word.

Errors (exact texts):
- "Result is undefined" (0 / 0), "Cannot divide by zero", "Invalid input"
  (tan 90°, √−1, ln 0, the logarithm of a negative number, an imaginary or
  an infinite result), "Overflow" (a result too large for libqalculate).
- "Cannot convert: no unit to convert from" ("1000 in g", "(20 + 5) to °F",
  a name holding 850).
- "Cannot convert to …" with calc's unit name, when the target is missing
  from the result or the result is more than an amount of it: "5 kg in ct"
  → "Cannot convert to ct", "1 ft lb in J" → "Cannot convert to J",
  "1 J in N" → "Cannot convert to N", "1 m in ft in" → "Cannot convert to
  ft·in", "5 kg in %" → "Cannot convert to %".
- "Below absolute zero": a single temperature amount (typed, or a name
  holding one) converted to or from a scale, when it lies below 0 K
  ("−300 °C in K"), and a line that is literally one scale plus or minus
  kelvin amounts with a result below 0 K ("20 °C − 300 K"). "−5 K in K" is
  not affected, and a line with + or − and a conversion is as in 0.6.4
  ("(20 °C + 5 K) − 30 °C in K" = "−5 K").
- "Cannot add 5 € and 1", "Cannot add 5 kg and 3 m": the first sum typed
  whose terms do not add up ("(5 € + 1) × 2" → "Cannot add 5 € and 1"),
  since 0.17.0 also inside a quotient ("1 / (5 € + 3)", "20 €/h + 5 km/h" →
  "Cannot add 20 €/h and 5 km/h"), each term in the units typed ("3 kWh + 5"
  → "Cannot add 3 kWh and 5"). A
  term that is zero is never named ("5 kg + 0 + 3 m" → "Cannot add 5 kg and
  3 m").
  Where none is found (a sum of more than 12 terms) only the kinds are
  named ("Cannot add an amount in € and a plain number").
- "Cannot add °F and °C": a sum of two temperature scales.
- "A temperature difference cannot be converted to °C" and "A sum of
  temperatures cannot be converted to °C" and "A scaled temperature
  cannot be converted to °C" (since 0.8.0, with the target's
  name; see "Temperatures" above).
- Since 0.8.0 (worded so since 0.8.1): "Cents next to a currency other
  than the euro: calc does not know which cents. Write them in that
  currency or in euros (0.50 $, 0.50 €)" (see "Currencies");
  "“45 € Bar”: write × or / between money and unit, or leave the unit out"
  (see "Money beside a unit"); "“Stunden” was not accepted as a name above;
  it is read as the unit hour" (see "Names").
- "No plain result": a unit under a root or a fractional power, or a unit
  in an exponent ("√(16 m)", "2^(3 m)").
- "Too complex": the line did not finish within its 300 ms, or a result or
  typed number lies beyond about 1e±100000, the printable limit, decided by
  its size alone and never by how busy the machine is ("1e100001",
  "2^(10^7)", "1000000!"; "1e99999" is still shown). Calc's other modes say
  "Overflow" beyond 1e+10000. A line that ran out of its 300 ms (not one
  beyond the printable limit) is calculated once more 2 seconds after the
  last change, when the machine is likely quieter (since 0.10.1); if it
  runs out again it stays "Too complex" until it or a value it uses
  changes, or its sheet is shown again (`Notepad::retryOutOfTime`). Since
  0.17.0 this holds from the first step to the last: a line that ran out of
  time while it was still being read ("√16 m²", "2 kg 500 g" ask
  libqalculate about their units), or whose number of days or hours could
  not be worked out, is "Too complex" too and tried again, never read or
  shown as something else.
- "Too long: more than 2,000 characters" (see "Lines").

Under the notepad, for the line with the cursor: "read as: …" (libqalculate's
reading with full unit names, references shown by their names), the error
message, or the question. Remembered answers that decided the line show as
small buttons; since 0.7.0 they take rows of their own under the reading,
beside "AI ✓", so nothing lies over the read-as text. Clicking one takes the
answer back. Answers to a question wrap onto a second row when they do not
fit.

### FreeText (German and English)

- Numbers: `,` or `.` as decimal sign; both together means the last one is the
  decimal sign ("1.234,56", "1,234.56"); several equal separators in groups of
  three are thousands ("1.000.000"). One separator before exactly three digits
  with 1–3 digits before it ("1,000", "12.500", not "0,500") is ambiguous:
  calc asks (keys `comma3`, `dot3`). A number may use calc's own minus sign
  in its exponent ("3e−20").
- Thousands grouped with spaces (since 0.8.0): one to three digits (no
  leading zero), then groups of exactly three, each after one space of the
  same kind (space, no-break or narrow no-break space), are one number and
  ask nothing: "10 000" = 10,000, "1 000" = 1,000, "1 234 567" =
  1,234,567, "1 234 567,50 €" = "1,234,567.50 €", "1 000 + 1" = 1,001.
  Three digits after the decimal sign could be one more group, so "10
  000,500" is not understood. Beside a name, a parenthesis or an amount the
  numbers stay two numbers next to each other ("a 10 000", "5 € 10 000":
  not understood).
- Clock times (since 0.8.0): a colon between a whole number and two digits
  below 60, right before hours or minutes, is a time: "1:30 h" is 1 h
  30 min, "1:30 min" is 1 min 30 s, read wherever "1 h 30 min" would be,
  and "4:30 min/km" is a pace (= "4.5 min/km"). A line with a time in hours
  shows the time it comes to in hours, unless a conversion is typed: "1:30
  h" = "1.5 h", "1:30 h * 3" = "4.5 h", "8:30 h + 1:45 h" = "10.25 h",
  "1:30 h in min" = "90 min"; "1:30 min" = "90 s". Not understood: a tight
  colon that is no clean time ("1:75 h", "1:5 h", "1:30:15 h"), and a time
  right after a division ("10/1:30 h", "90 km / 4:30 min/km"). With spaces
  around it the colon divides, as before ("90 : 30 h" = "3 h^−1").
- Invisible characters (since 0.7.0): zero-width spaces and joiners, the
  byte order mark, the word joiner, soft hyphens and every other Unicode
  format character (Cf, such as text-direction marks) count as a separator,
  like a space nobody typed: "5+3" with a zero-width space on each side of
  the "+" is 8, but they never join what they stand between (2, a
  zero-width space and 0 are two numbers and not understood; a soft hyphen
  inside "Liter" splits it into two words). A "not understood" message
  names an emoji whole.
- Asked about as well: "Pfund"/"pfd" (`pfund`: pound 453.59 g or German 500 g,
  a unit `pfund_de` calc adds to libqalculate, or pound sterling) and
  kb/mb/gb/tb in lower or mixed case (`bits:kb` …: bytes or bits; kB, KB,
  MB, GB, TB are bytes). The remembered answer names the answer chosen
  ("Pfund is pound sterling (GBP)").
- Asked about since 0.10.0 (gate G155), each only where two readings are:
  - `inch`: one typed number, "in", one unit of length and nothing else
    ("5 in cm", "12 in mm", "10 in ft"). The number has no unit, so until
    0.9.0 the line was refused ("Cannot convert: no unit to convert from");
    the "in" may as well be the inch. "What does “5 in” mean?": "5 inches"
    (calculated as "5 in in cm" = 12.7 cm) or "5 without a unit" (refused
    as before). Not asked for a name ("a in cm"), another conversion word
    ("5 to cm"), a calculation before it ("2 + 3 in cm") or a target that
    is no single length ("5 in kg", "10 in m²", "5 in km/h").
  - `date`: three numbers written tight like a date with a day, a month and
    a year that exist: `d/m/yyyy` or `m/d/yyyy` (1–31 and 1–12 in either
    order, the year 1900–2100) and `yyyy-mm-dd` (two digits each, the ASCII
    hyphen), with nothing glued on in front or behind ("1/2/2026",
    "31/12/2026", "2026-02-01", also after a label or in parentheses).
    Until 0.9.0 these were quietly two divisions (0.000246791707798618) or
    two subtractions (2,023). The answers are the calculation ("1 ÷ 2 ÷
    2026", "2026 − 02 − 01") or "a date"; since 0.13.0 a line answered "a
    date" is calculated as one (see "Dates in the notepad"), and a date
    used in nothing that dates allow is an error ("“1/2/2026” is a date:
    add or subtract days, weeks, months or years"; never a number, and
    nothing the AI is asked about). Dates with dots ("24.12.2026") are
    dates without a question. With spaces ("1 /
    2 / 2026"), a part that does not exist ("13/13/2026", "2026-13-01"),
    one digit in the ISO form ("2026-2-1") or more glued on ("1/2/2026/2")
    the line divides and subtracts as always.
- Conversion: the last of "in", "nach", "zu", "als", "to", "into", "as", "→",
  "->" that is followed only by units; "in" right after a number is the inch.
  "in %", "in Prozent", "als Prozent", "to percent", "as %" and "to %" after
  a value without a unit show it in percent, never the inch ("1/8 in
  Prozent" = "12.5 %"); a value with a unit gives "Cannot convert to %". It
  converts only at the end of a line, or inside parentheses around the whole
  line ("(1/4 in %)" = "25 %"); with anything after it ("0,5 in % * 2",
  "0,5 in % in m") the line is not understood. "in ‰" and "in Promille"
  are not understood. A name for such a line holds the plain value
  ("Anteil = 1/4 in %" shows 25 %, "Anteil" below is 0.25).
- Operators: plus/und, minus/weniger, mal/x (only between values), durch,
  geteilt durch, hoch, pro (division), "im Quadrat"/"zum Quadrat", "²", "³",
  "Wurzel (aus|von)", "Quadratwurzel", "Kubikwurzel", "19 % von 340"
  (share), "340 + 19 %" (libqalculate's percent increase), ":" and "÷".
  A "%" or "‰" with no value before it is not understood (since 0.16.0):
  "5 + %", "(%) * 3", and at the start of a line "% von 340",
  "Prozent von 50", "‰ von 1000", "% of 50". So is a second "%" or "‰"
  right after the first (since 0.17.0): "200 € + 10 %%", "10 % Prozent".
  "x" is the multiplication also after inches typed as "in" ("12 in x 8 in"
  = "96 in²") and before a sign written right at its number ("5 x -3" =
  −15); "5x - 3" and "5 x - 3" stay not understood.
  English words (since 0.7.0): "divided by", "multiplied by", "times",
  "squared", "cubed", "to the power of", "square root of", "cube root of",
  "mod"/"modulo". The remainder of mod has the sign of the divisor, like
  Scientific's Mod key: −7 mod 3 = 2, 7 mod −3 = −2. "**" typed together is
  the power ("2**3" = 8).
- Divided by a price or rate (since 0.17.0 for every unit): a rate written
  tight after a division is one amount, as a name for it would be: "100 km /
  50 km/h" = "2 h", "90 € / 0,30 €/kWh" = "300 kWh", "90 € / 1,80 € pro
  Liter" = "50 L". A rate per more than one unit or per a number of units
  only with spaces around the division ("900 kg / 15 kg/m²/h" = "60 h·m²",
  "60 L / 6 L/100 km" = "1,000 km"; "60 L/6 L/100 km" divides from the left).
  With spaces around every slash the line divides from left to right ("100
  € / 5 € / m²" = "20 m^−2"). An unspaced fraction is the number of its
  unit: "1/2 kWh/m²" = "0.5 kWh/m²", "1/2 L/100 km" = "0.005 L/km", and after a spaced × too: "200 € *
  1/2 %" = "1 €", "20 €/h * 1/2 h" = "10 €".
- Refused as unclear (since 0.7.0), "not understood": two binary operators
  in a row ("5 / / 2", "5 * * 2", "2 * * 3"; only a sign may follow an
  operator, "2 * −3"); a number right after ², ³, "im Quadrat", "squared"
  or "!" ("7²3", "5 m² 3").
- Tax and discount labels (since 0.8.0): after a percentage that is added,
  "MwSt", "USt", "VAT", "Mehrwertsteuer" and "Umsatzsteuer" are only a
  label: "100 € + 19 % MwSt" = "119 €", also with USt, VAT, Mehrwertsteuer
  or Umsatzsteuer. "Skonto" is a label only after a percentage that is
  taken off: "100 € − 2 % Skonto" = "98 €" ("-" works as "−"). A tax is
  never taken off and a cash discount never added, so "119 € − 19 % MwSt"
  and "100 € + 2 % Skonto" are not understood, and so is such a word
  without a percentage before it ("100 € MwSt") or with nothing added to
  ("19 % MwSt").
- Powers and roots (since 0.7.0): a power word or sign after another power
  applies to the whole value before it ("2 cubed squared" = 64, "2³^2" = 64);
  chains typed with ^ only keep the usual right-to-left reading ("2^3^2" =
  512). A raised ² or ³ right after the exponent of a typed ^ is that
  exponent's power ("2^3²" = 2^9 = 512, "2^+3²" too). Two raised digits written together
  ("10²³", "2³²") are not understood, and since 0.8.0 so is a raised digit
  behind a gap (any space, also an invisible one) after another power
  ("2² ³", "2^3 ²"): it could be (2²)³, 2^(2³) or a slip. "2^3²", "(2^3) ²"
  = 64 and "2² squared" = 16 have one reading. A power after a percent applies
  to the whole percentage ("10 %²" = "10 % im Quadrat" = 0.01), and since
  0.17.0 a percent in an exponent belongs to the exponent ("100 ^ 50 %" = 10).
  A function name without parentheses takes the number, a name or a constant,
  with its sign, together with the power, factorial or parenthesised exponent
  after it ("log 10^3" = 3, "log 10^(1+2)" = 3, "sqrt 3!" = √6), and with its
  angle unit ("sin -30°" = −0.5, "cos pi rad" = −1). An angle unit further on
  ("sin pi/6 rad", "sin 30/2°", "cos 2pi rad") leaves open what the sine is
  of: not understood; "sin(pi/6 rad)" is clear. A root without
  parentheses (√, Wurzel aus/von, Quadratwurzel, Kubikwurzel, sqrt, cbrt)
  takes the number with its percent ("Wurzel aus 25 %" = 0.5), and the unit
  after its number only when that is one unit with an optional power ("m²",
  "m^2", "m hoch 2", "m im Quadrat", "qm", "ha", "Liter"), the root of it
  is a plain unit, and the unit ends there (end of line, closing
  parenthesis, a conversion, + or −): "Wurzel aus 16 m²" = "4 m", "Wurzel
  aus 16 m im Quadrat" = "4 m", "Kubikwurzel aus 8 Liter" = "0.2 m",
  "Wurzel aus 1 ha" = "100 m". Otherwise the root takes the number and the
  unit follows, as in 0.6.4: "√16 km/h" = "4 km/h", "√9 m" = "3 m",
  "Wurzel aus 16 m²/s²" = "4 m²/s²", "√16 m² pro Monat" = "4 m²/month",
  "√4 m² kg" = "2 kg·m²".
- Compound amounts (since 0.7.0): neighbouring amounts with nothing between
  them are one amount and are added, but only when they are of one kind
  (Qalc decides, `sameKind`) and each unit is strictly smaller than the one
  before, and only where a value begins: at the start, after + − × ÷ or
  their words, after an opening parenthesis or after a root. After another
  function the function takes its number and the amounts are read as in
  0.6.4 ("log 100 m 50 cm" = "2.5 m"). One unit typed with two prefixes comes out in the first, larger
  one (the prefix rule under "Results"): "2 kg 500 g" = "2.5 kg", "1 m
  80 cm" = "1.8 m". Different units are added the way libqalculate adds
  them, mostly into the smallest: "1 h 30 min" = "90 min", "1 h 30 min
  15 s" = "5,415 s", "2 d 3 h" = "51 h", "5 ft 11 in" = "71 in", "1 h 30 min
  * 2" = "180 min"; but "1 Jahr 6 Monate" = "1.5 year". Money is shown in
  its currency ("5 Euro 50 Cent" = "5.50 €"). "in h" after it gives another
  unit ("2 h 30 min in h" = "2.5 h"). A power or an unspaced fraction in
  front belongs to the first number ("3^2 m 20 cm" = "9.2 m", "1/2 kg
  500 g" = "1 kg"); a spaced division divides by the whole amount ("10 /
  2 kg 500 g" = "4 kg^−1"). Not understood: amounts of different kinds or
  two currencies ("2 kg 3 m", "5 € 3 $"), units not in falling order
  ("4 m 5 m", "3 € 2 €", "30 min 1 h", "1 ft 1 m"), a bare number right
  after an amount ("1 m 80", "1 h 30"; euros and cents below), like "5 3",
  a number before the amounts ("1 1/2 h 15 min"), a fraction or power in
  front of the leading fraction or power ("1/2^2 kg 500 g", "1/2/2 kg
  500 g"), and a closing parenthesis before unit, number, unit ("(2) kg
  500 g", "(1,5) h 30 min"). Since 0.17.0 a name may be the first number
  (with n = 2, "n kg 500 g" = "2.5 kg").
- Euros and cents (since 0.8.0): a whole number of euros followed by
  exactly two digits is euros and cents: "5 € 50" = "5.50 €", "5 Euro 50"
  = "5.50 €", "1 euro 20" = "1.20 €", "5 € 50 + 2 €" = "7.50 €". Only the
  euro, and only where nothing that could belong to the two digits follows
  them: "5 $ 50", "5 € 500" and "5 € 50/2" stay not understood.
- Multipliers (since 0.7.0): after a number, Tsd/Tsd./Tausend/thousand =
  1,000; Mio/Mio./Million/Millionen/million = 1,000,000; Mrd/Mrd./Milliarde/
  Milliarden and lower-case "billion" = 10^9 ("3 Mio" = 3,000,000; "2.5 Mio
  €" = 2,500,000 €). "Billion" with a capital B is not understood (German
  Billion = 10^12). Refused ("not understood"): such a word anywhere else
  ("5 + Mio"), after a number that is divided by ("1/2 Mio", "100 / 2 Mio";
  allowed when what is divided is an amount in words too: "2 Mrd / 80 Mio" =
  25), and in an exponent, also with a sign ("2^-1 Tsd").
- Units: German and English names and the usual symbols (lists in
  `freetext.cpp`); every English name is checked against libqalculate in the
  tests. Watt-hours become watt × hour; calc adds a "Wh" unit to show the
  results. New since 0.7.0: m2, m3, km2, km3, cm2, cm3, mm2, mm3, dm2, dm3,
  qm, sqm, sqft, "sq ft", "sq m", cbm, ccm, Bar, Millibar, Ltr, Std., Min.,
  Sek., DM (= DEM), Promille and ‰ ("0,5 Promille von 1000" = 0.5), Bit, Ah,
  mAh, N, kN, Newton, Dezimeter, Mikrogramm, Megawatt, Gigawatt,
  Pferdestärke(n) (= PS), Zentner (50 kg), Lichtjahr/lightyear/"light
  year"/ly, au, acre(s), hp/horsepower (mechanical, 745.69987158227022 W),
  stone, mmHg, and the US kitchen measures cup(s), tbsp/tablespoon,
  tsp/teaspoon, "fl oz", pint(s), quart(s)/qt with the converter's "(US)"
  values. "Cup", "Tbsp" and "Tsp" are read like the lower-case words; "CUP"
  is the Cuban peso. "degrees Celsius/Fahrenheit" is the temperature scale.
  "Mm" and "MM" are not millimetres.
- Label-like unit words: a unit word calc reads only since 0.7.0 that
  stands before a number or an opening parenthesis and is not itself the
  unit of an amount ("Bar 50 €", "Min. 5 €", "Bar (50 €)", "- qm 20",
  "(Bar 50 €)") is not understood, since there it is more likely a label. Words of 0.6.4 keep their reading there: "kg 5" = "5 kg",
  "EUR 20" = "20 €", "$20" = "20 $". A unit or currency before its number is
  read as if it stood behind it, also in a division (since 0.17.0):
  "€1200/€400" = 3, "$60/12 months" = "5 $/month", "kg 5/kg 2" = 2.5.
- Written in two words or with a hyphen (since 0.17.0): "20 Quadrat Meter"
  = "20 m²" (a unit of length only; "5 Quadrat kg" is not understood), "50
  Euro-Cent" = "50 ct".
- Money beside a unit (since 0.8.0): money and a unit next to each other
  with no operator between them would be multiplied by libqalculate, and
  nobody means that product. The line shows "“45 € Bar”: write × or /
  between money and unit, or leave the unit out" instead: "45 € Bar",
  "5 € cup", "20 € h", "Monat 50 €", and a name holding money (with Miete =
  850 €, "Miete h"). Also when the money is divided by a plain number
  ("Monat 50 € / 2"), when a plain number stands between them ("20 €
  (1/2) h", "20 € √4 h") and when the money stands below a fraction line
  ("(10 / 2 €) h"; below a fraction line means up to the next plus or
  minus: "(10 € / 2 + 5 €) h" is refused too). A constant counts as a plain
  number ("20 € pi h" is refused, "20 € pi" = "62.83 €"). A price per unit
  times an amount is calculated as always when the unit after the slash is
  of the kind of the amount: "12 €/h 3 h" = "36 €", "(2 h) 20 €/h" =
  "40 €", "(2 h) 20 €/min" = "2,400 €"; "kg 50 € / h" is refused. Money
  divided by money is calculated: "(10 € / 5 €) h" = "2 h".
- Currencies (since 0.5.0, the converter's rate table, see "Exchange rates"):
  € $ £ ¥, ISO codes in upper case for every currency the table has ("AFN";
  an upper-case code calc has a rate for always means the currency: "SEK" is
  the krona, while "sek" and "Sek." are seconds and "SEK." is never seconds),
  in lower case only where the code is no word ("all", "top", "mad", "try"
  stay unknown; lower-case "cup" is the US cup since 0.7.0), and
  German/English names ("Euro", "Dollar", "US-Dollar", "Franken",
  "Schweizer Franken", "Pfund Sterling", "Yen", "Bitcoin", "Cent"/"ct" =
  euro cent …, list in `freetext.cpp`). "cent", "cents", "Cent" and "ct"
  are euro cents, as in 0.6.4, beside euros. Since 0.8.1 they are refused
  beside and converted to every other currency as well ("50 £ + 50 cents"
  was "58.79 €", "50 ct in GBP" "0.43 £", "5 CHF + 50 ct" "5.78 €"), with
  the message below. Since 0.8.0 cents next to any dollar are refused,
  because which cents are meant calc cannot know: every currency
  libqalculate names a dollar counts (USD, CAD, AUD, NZD, HKD, SGD, TWD
  …), typed or behind a name. "50 $ + 50 cents", "50 ct in $", "50 ct in
  USD", "50 CAD + 50 ct", "50 ct in CAD", "50 ct in AUD", "5 NZD + 20
  cents", "50 ct in HKD", "50 ct in SGD", "50 ct in TWD", and dollars
  behind a name (with Preis = 5 $ or Preis = 5 CAD, "Preis + 50 ct"; with
  Lohn = 20 $/h, "3 h × Lohn + 50 ct") show "Cents next to a currency
  other than the euro: calc does not know which cents. Write them in that
  currency or in euros (0.50 $, 0.50 €)"; since 0.8.1 the same for pounds
  and every other currency, typed or behind a name ("Preis = 5 £", "Preis
  + 50 ct"). "Pfund" asks between
  pound, German Pfund and pound sterling. A currency without a rate is an
  error ("No exchange rate for “Franken”"). Money is shown like the
  converter shows it (the currency's minor units). Every currency result
  carries the date of its rates: pale next to the result ("Nov 13"), and in
  the "read as" line "ECB rates of Nov 13, 2026" ("ECB and market rates of
  …" when both sources are involved, then the older date); the old fixed
  euro currencies ("100 DEM in EUR") say "fixed euro rate". libqalculate's
  warning about old rates refuses nothing; the age is in the date.
  Since 0.10.0 rates that are not as new as they could be say so (the
  line's map has `ratesState`): "offline" when the source of one of the
  rates could not be reached the last time, or only the rates that ship
  with libqalculate are there; otherwise "outdated" when three or more
  working days (Monday to Friday) lie between the date of the rates and
  today (`RateTable::outdated`: the ECB publishes on working days only, so
  Friday's rates on a Monday, or Thursday's on the Tuesday after Easter,
  are not outdated). The word then stands beside the result in place of
  the date, in the error colour ("108 $ · offline"), and the reading under
  the notepad has both ("… · ECB rates of Nov 11, 2026 · outdated"). The
  result is the same either way; nothing is refused. A change of a source
  from reachable to not, or back, recalculates the notepad at once.

### Names

"name = expression" names the line's result. A name is letters, digits, `_`
and single spaces, each word starting with a letter; it can be used in the
lines below it in any case, the latest definition winning. Where a name is
typed in a spelling that is one of calc's own words, that word keeps its
meaning (with "M = 5", "3 m" is three metres and "M * 2" is 10).
Since 0.17.0 a name may be glued to a number, as units are ("3Miete" is
"3 Miete", "5N" below "N = 3" is 15 like "5 N"); "1e5" stays a number.

- Refused as names: a word calc read in 0.6.4 already ("kg", "h", "x",
  "Stunden", "Liter", "m", "bar", "bit", "PS"), and kb, Mb, Gb, Tb, Pfund and
  Pfd in any case ("… is a word calc reads itself; choose another name").
  Since 0.8.0 a later line that uses such a word bare, as if the name had
  been taken (at the start, after an operator or an opening parenthesis,
  with no number beside it, or divided by with a space), shows a hint
  instead of a number: below "Stunden = 8", "Stunden × 20 €" and "160 € /
  Stunden" are "“Stunden” was not accepted as a name above; it is read as
  the unit hour". With a number, in a price per unit or as a conversion
  target the word is the unit as always ("3 Stunden" = "3 h", "20 € pro
  Stunden" = "20 €/h", "180 min in Stunden" = "3 h").
- A word calc reads only since 0.7.0 (N, kN, Bar, Bit, Ah, mAh, DM, qm, cbm,
  ccm, cup, tbsp, hp, au, ly, mod, stone, acre, pint, quart, qt, Promille,
  Zentner, Mio, Mrd, Tsd, Million, Milliarde, Tausend, squared, cubed,
  Ltr …) may still name a line, as it could in 0.6.4. From that line down
  the name holds where it is typed; above it the word keeps calc's meaning
  ("3 N" above "N = 4" is three newtons). "Std.", "Min." and "Sek." cannot
  be names, because a name has no full stop ("Std. = 4" is not understood),
  and "Std", "Min" and "Sek" are refused as words calc reads itself.
- A name of several words is always a name, as in 0.6.4 ("Miete Juni",
  "pro Kopf", "per day", "Nach Rabatt"); "Miete" inside "Miete Juni" is not
  a use of a name "Miete". Where such a name consists only of words calc
  reads itself, or begins or ends with a joining word (pro, per, in, von,
  nach …), and stands right after an amount in a later line ("1000 € pro
  Kopf", "50 km per day"), that line shows "“pro Kopf” is a name here:
  write × before it or rename the line" instead of guessing.
- A name of an earlier line brings the units it was typed with, so
  "Strecke * Verbrauch" (390 km, 7 l/100 km) gives "27.3 L" like the same
  amounts typed in one line.
- A name whose line is just a percentage ("Rabatt = 15 %", "MwSt = 19
  Prozent", "15 percent", also with a no-break or zero-width space before
  the sign, with an en dash as the minus, as ",5 %", and the "−(15 %)" the
  ± key writes; shown as 0.15) counts below as if the percentage were typed
  where the name stands: with Preis = 200 €, "Preis − Rabatt" = 170 €,
  "Preis + Rabatt" = 230 €, "Preis * Rabatt" = 30 €, "50 − Rabatt" = 42.5,
  "Rabatt + 5 %" = 0.2. "read as" then shows the percentage, not the name
  ("Preis − Rabatt" reads as "Preis × (85 × percent)"). A name whose line
  calculates a share ("Anteil = 15 % von 200") is its value (30), and
  adding it to money is refused ("Cannot add 200 € and 30"). A permille is
  the percentage it comes to: with "Rabatt = 15 ‰", "200 − Rabatt" = 197.

### The lines above (since 0.9.0)

A line can use the lines above it in its block (since the last empty line)
without a name (models: Soulver, Numi; chosen by the owner on 26 Nov 2026):

- A line whose calculated part begins with an operator (`+`, `*`, `×`, `/`,
  `÷`, `^`, or a minus followed by a space) carries on from the result of the
  nearest line above with a result: below "100 €", "+ 20 %" = 120 €, "× 3",
  "- 60 €", "/ 2". Notes, comments and lines without a result in between are
  passed over. A minus right before a number ("-5") is a negative number.
  With no line above in the block the line means what it always did
  ("+ 5" = 5).
- "prev" or "vorher" in a line with an operator is that result
  ("prev × 2", glued to a number "2prev + 1"); without a line above: "Nothing above to carry on from". In a
  line without an operator the words stay text ("was war vorher" is a note).
- A line that is only "Summe", "sum", "total", "gesamt" or "insgesamt" adds
  up the results above it in the block; "Mittel", "Mittelwert",
  "Durchschnitt", "average", "avg" or "mean" averages them (also as
  "Alles = Summe"). Units and currencies are added as in a typed sum, so a
  mix is refused ("Cannot add …"). An earlier Summe or Mittel line in the
  same block is left out, so "1, 2, Summe, 4, Summe" gives 3 and 7 (a line
  "Summe" that used a name "Summe" is no sum and counts). A named percentage
  counts with its value: "100", "Rabatt = 15 %", "Summe" is 100.15. With no
  result above: "Nothing above to add up (since the last empty line)".
- Since 0.10.1 such a word may carry a conversion: "Summe in h", "Mittel to
  km", "gesamt in Stunden", "sum als min" (in, to, als, as, nach, → or ->,
  then the target, comments and "read as" as on any line). The whole sum or
  average is converted; a target that does not fit is an error as on any
  line. Such a line is left out of a later sum like any sum, and a name
  "Summe" still wins ("Summe = 3 h", "Summe in min" is 180 min), as does a
  name that is the whole line ("Summe in Stunden = 3 h").
- "prev" is the name the user defined wherever one is; a line that uses only
  such names is calculated with them ("prev = 5", empty line, "prev × 2" =
  10).
- A name the user defined wins: with "Summe = 5" above, "Summe" is 5; with
  names "prev" and "vorher", "prev × 2" uses the name.
- "read as" shows the results used in place of the line above. Such a line
  is never sent to the AI.
- Every line of a block above such a line keeps its result in its own
  reference slot, as a named line does, so a change above calculates the
  line again (Notepad::withAbove, recalculate).
- A result is kept while nothing it depends on changes (0.17.0,
  `Notepad::Calculated`, `reuseKey`): the line's text, the values it uses,
  its answers, the rates, the day, the AI switch. So a line that only moves,
  or whose sheet is hidden and shown again, is not calculated again, and it
  keeps its reference slot. A new value always goes into a free slot, and
  slots no line holds any more are given back after the whole pass
  (`releaseSlots`): a line still to be calculated never finds another value
  behind its reference. A new input of a result belongs in the key.

### Lines

- What is calculated in a line (without name, label or comment) may be at
  most 2,000 characters long. A longer part is never read: with a digit in
  it the line is the error "Too long: more than 2,000 characters", without
  one it stays a note. Since 0.8.0 a digit inside a word ("H2O", "A4",
  "covid19") does not count here, so a long line whose only digits stand
  inside words is a note, as a short one is. A line of more than 20,000 characters is always a note
  and is not read at all, even when it holds numbers.
- Each line has its own 300 ms limit ("Too complex" beyond it; tried once
  more after a pause, see "Too complex" above).
- After a change calc calculates again only the lines whose text, answers or
  used names changed, plus every line the AI fallback took part in. Every
  other line keeps its result, which is exactly what a fresh calculation
  would give. New rates, turning the AI on or off, and loading the notepad
  recalculate every line.

Answers: "this time" holds for that line (by its text, saved in the session;
every line of the sheet with that text follows at once, also one further up);
"always" holds for every line and is kept in
`$XDG_CONFIG_HOME/calc/settings.json` (`freetext.always`, 0600).
Since 0.11.4 an answer given for one line shows under that line's reading
like an "always" one, as "this line: …  ✕", and the click takes it back for
that line (`Notepad::unanswer`): the line asks again, or goes by the
"always" answer where there is one. Before, such an answer could only be
left behind by changing the line's text.

### Keys

The keys write into the line with the cursor (`Notepad::applyKey`, one
undoable edit): digits and "." as typed; + − × ÷ with spaces; % appended;
⌫ deletes a character (an emoji as a whole) or a whole spaced operator; CE empties the line; C
empties the notepad (Ctrl+Z brings it back); = starts a new line below; ±,
1/x, x² and √x work on what the line calculates (after a name or label):
"−850", "1 ÷ (…)", "(…)²", "√(…)", a single number or name without
parentheses. On a conversion line they work on the amount before the
conversion word ("5 kg in lb" with ± gives "−(5 kg) in lb", with x²
"(5 kg)² in lb", shown in lb²); the conversion word is found the way the
line is calculated, so an "in" inside a name ("Gewicht in kg") is never
taken for one. On a line ending in "=" they work on the calculation before
the "=". On a line that carries on from the line above they name its result,
since 0.17.0: "+ 20 %" below "100" with x² gives "(prev + 20 %)²" = 14,400
("vorher" where "prev" is a name of the user's); "Summe" and "Mittel" cannot
be part of a calculation, so there they do nothing. A key that would leave a
line calc cannot read, or one without a value, does nothing: x² on "100 €",
1/x on "0" (the Windows Calculator writes "Cannot divide by zero" there), any
of them on a note or an unfinished "5 +". On an empty line they begin one.

### Suggestions while typing (since 0.10.0, gate G157)

While a word is typed, a small list under the cursor offers ways to finish
it (`Notepad::completions`, the list in `StandardPage.qml`):

- When: the word before the cursor has at least two letters and the cursor
  stands at its end (a word glued to a number, "5Kilom", starts at its
  first letter). There is no list in a comment (after "#" or "//"), in the
  name or label in front of the calculation ("Miete = …", "Rent: …"), and
  when the only suggestion is the word as it stands (in any case).
- Notes get none. A line is a calculation when its calculated part (without
  name, label and comment, the whole line and not only what is before the
  cursor) has a digit outside a word, one of `+ - − – × * / ÷ ^ ( ) % ‰ √ =`,
  or the line names its result ("x = …"). In any other line only its first
  word, while it is the whole calculated part, gets a list, and that list
  holds only the names of the notepad ("Mi" → "Miete" for "Miete × 12").
  So "Einkaufen mit Mi", "Groceries" or a lone "Su" sprout nothing, and an
  operator word ("Strom mal Ki") does not make a line a calculation.
- What: the names of every other line of the notepad, as they were typed;
  then a fixed list of words calc reads (`Notepad::completionWords`):
  German and English units and currencies ("Kilometer", "Stunden", "miles",
  "Euro", "Dollar"), percent and amounts in words ("Prozent", "Millionen"),
  functions ("sqrt", "Wurzel aus", "sin") and calc's own words ("Summe",
  "Mittel" and their other forms, "prev", "vorher") and, only behind a
  conversion word and after the units (behind "as" and "als" before the
  units, since 0.11.3: "1,5 h als Da" offers "Dauer" first, "1,5 h in Da"
  "days"), the ways to show a result ("Bruch",
  "Dauer", "hexadezimal", "binär", "fraction", "duration", "hexadecimal",
  "binary"; see "Show as …"). No abbreviations such
  as "km": too short to be worth a list. A test checks every word against
  FreeText ("5 <unit>", "<function>(16)", "Wurzel aus 16") and the words in
  notepad lines ("Summe" under two lines).
- Order: behind a number, ")", "%", a currency sign, a unit, a conversion
  word ("in", "to", "nach", "als", …), "pro"/"per" or "/" right after an
  amount ("20 €/St") the units come first, then names, functions, calc's
  words. At the start of the calculation, behind an operator, "(" or an
  operator word ("mal", "durch", "von", …) the names come first, then
  functions, calc's words, units. Anywhere else: names, units, functions,
  calc's words. Within a group the order of the list; at most 6 entries, no
  word twice (a name "Stunden" hides the unit of that spelling).
- The word is matched by its beginning in any case ("mie" → "Miete"); a name
  keeps its spelling. A function written in lower case ("sin", "sqrt") is
  offered only for a word typed in lower case, so a German noun ("Si…")
  does not bring up "sin"; "Wurzel aus" and "Betrag" match in any case.
  "Summe", "Mittel" and their forms only where they work: as the whole
  calculation of a line that names its result ("Alles = Su"); "prev" and
  "vorher" in any calculation.
- Keys, only while the list is shown: Tab and Enter take the marked entry
  (the first until an arrow was pressed; the user's choice in 0.10.1, it was
  Tab only before an arrow); ↓ and ↑ choose (round the list; the first ↓ goes
  to the second entry, the first being marked already, since 0.11.3; ↑ first
  goes to the last); Esc closes only the list and leaves text and cursor as they
  are, so Esc and then Enter makes a new line after a word as typed. With
  the list closed Enter makes a new line as always. A key with Ctrl, Alt, Meta or Shift and every
  other key types as always; typing on filters the list. A click on an entry
  takes it. Taking one replaces the word by the entry, and one Ctrl+Z
  gives back the letters as typed (since 0.11.3; two steps before).
- The list is not a popup: it never takes the keyboard and is none of the
  window's overlays; Esc through the window (`closeTopPopup`) closes it too.
  It closes when the cursor leaves the word (moving the cursor never opens
  it), the notepad loses the keyboard (a menu opens), help, the navigation
  pane or a sheet cover the page, or the mode changes. It lies under the
  cursor, above it when there is no room below, and always inside the page
  (checked at 320 × 500).
- The lookup only reads the text (no calculation; it runs on every key) and
  the list never changes the text by itself, so how the notepad calculates
  is the same with or without it.

### Memory and history

Preliminary, to be revisited after the user tried it:
MS, M+, M− take the result of the line with the cursor (only a number
without unit; the keys are disabled otherwise), MR and a click in the memory
list put the value at the cursor, MC clears. Since 0.6.2 a line that was
typed in goes into the history when the cursor leaves it with a result (also
by Enter or "="); only moving through lines adds nothing, the same entry as
the newest is not added twice, an AI line comes in once the answer is there.
A click on a history entry puts its result at the cursor. A value put into
the notepad is written so the notepad reads it as the same number: no
thousands commas, an exponent as "e+"/"e-" ("1e+18", "3e-20"), a negative
amount in parentheses ("(−8)"), and "1.234" as "1.2340" so that no thousands
question is asked. Since 0.17.0 also: "0xFF" and "0b101" as the decimal
number, "m⁴" as "m^4", a fraction in parentheses ("(3/4)"). A result in
coulombs is not read back. It is the number as shown (16 significant digits), not
the exact value: 1/3 from memory is 0.3333333333333333.
The keyboard belongs to the notepad's text in this mode; Ctrl+C/V copy and
paste text; F1 opens help ("?" is typed); Ctrl+H shows the history.

### Show as … (since 0.10.0)

Four ways to show a result differently are typed as a conversion at the very
end of a line, after any of the conversion words ("in", "als", "as", "to",
"nach", "zu", "into", "→"); the word must be the whole target:

- "as fraction", "als Bruch", "in Bruch": an exact value without a unit as a
  reduced fraction, numerator and denominator without grouping: "0,75 as
  fraction" = "3/4", "1/2 + 1/3 as fraction" = "5/6", "−0,75" = "−3/4",
  "6/3" = "2", "15 % as fraction" = "3/20". Refused: a value that is not
  exact, such as a root or pi ("No exact fraction: the value is not exact"),
  a value with a unit ("Only a number without a unit can be shown as a
  fraction"), a numerator or denominator of more than 16 digits ("No short
  fraction: more than 16 digits").
- "in hex", "in hexadezimal", "as hexadecimal" and "in binary", "in binär",
  "in bin": a whole number without a unit in base 16 or 2, written "0xFF"
  and "0b101", a negative one "−0xFF". Refused: anything else ("Only a whole
  number can be shown in hex"), and a number of more than 64 bits ("Too
  large to show in hex: more than 64 bits").
- "as duration", "als Dauer", "in Dauer": an amount of time in days, hours,
  minutes and seconds, leaving out what is zero: "1,5 h as duration" =
  "1 h 30 min", "3725 s" = "1 h 2 min 5 s", "51 h" = "2 d 3 h", "90,5 s" =
  "1 min 30.5 s", "0 s" = "0 s"; a negative time is "−(1 h 30 min)". Weeks,
  months and years are not used (a week is "7 d"). The seconds are first
  rounded to the 16 significant digits shown, so a value a hair off comes
  out whole and 60 s carry over: "√2² × 60 s" = "2 min",
  "3599.99999999999999999 s" = "1 h". When those digits do not reach down to
  a second (from 10^16 s on), only days are shown, as a decimal number
  ("1e25 s" = "1.157407407407407e+20 d"). The notepad reads what it
  shows back as the same time. Refused: everything that is no amount of
  time ("Only an amount of time can be shown as a duration").

Anywhere else the words are not understood, as before 0.10.0 ("5 hex",
"255 in hex + 1", "255 in hex in binary"), and they can still name a line
("Dauer = 3 h"; the name then wins). A name for such a line holds the plain
value, as with "in %" ("Teil = 0,75 as fraction", "Teil × 4" = 3). Such a
result is no plain number for the memory keys. "read as" ends in
"→ fraction", "→ hexadecimal", "→ binary" or "→ duration".

A right-click on a result in the notepad opens a menu (`Notepad::showAs`):
"Copy result" (the result as shown), then every other way that result can
be shown: "Fraction", "Hexadecimal" and "Binary" for a number, "Duration"
for a time, and the other units of the result's kind from a fixed list
(length, mass, time, volume, area, speed, temperature, energy, power,
pressure, data, and for money €, $, £, CHF and ¥). A kind is the result's
when its first unit converts to exactly that unit ("100 km/h in mm" comes to
mm/h, so a speed is offered no lengths). A line that already has such a
conversion is also offered "Decimal", the plain number without it. Each
entry shows the result it gives and is only there when calc calculates one
that differs from what the line shows and from the entries before it; at
most 12 entries. Since 0.11.4 the menu is as wide as its longest entry
needs (at least 19 times the font size, at most the page less 8 px) and
shows every result whole: where even that is too narrow the result gets
smaller, down to 0.7 of the menu's size, and past that goes onto a second
line (64 binary digits at 320 px); never "…" (before, 16 digits were cut
in the middle). Choosing one writes the conversion into the line as text
("5 km" becomes "5 km in mi"): after what the line calculates, in front of
a comment, in place of a conversion that is already there and of a trailing
"=". "5 in cm" answered as inches converts "5 in": a new unit goes behind
the "in" ("5 in in mm"), and no plain number is offered. The line's "this
time" answers go with its new text, so "1,000 m" answered as thousands
becomes "1,000 m in mm" = 1,000,000 mm without asking again
(`Notepad::useShowAs`). The line is then read and calculated like any typed line, and one Ctrl+Z
takes it back and leaves what was typed (since 0.11.3: what a menu, the
suggestion list or a rewriting key writes is one undo step of its own,
`Notepad::writeAsOneStep`; before, a conversion written right behind typed
text went back together with the typing, and a replacement took two steps;
since 0.17.0 what is typed right behind it is a step of its own too).
A plain number offers no units, also when "a number before 'in' is in
inches" is answered for always (since 0.11.3).
No menu for a line without a finished result or one the AI read. A line
"Summe" or "Mittel" offers the units of its kind too (since 0.10.1; before,
"Copy result" alone): "Summe" under "30 min" and "90 min" offers "s",
written as "Summe in s", and "Summe in h" offers the others in place of
"in h".

### Copy and save with results (since 0.10.0)

Above the notepad a bar holds the notepad's menu ("⋯", at the right):

- "Copy with results" puts the notepad on the clipboard as text: every line
  as typed and, in a second column, its result.
- "Save as …" opens the system's file dialog with three kinds of file: Text
  (*.txt, the same two columns), Markdown table (*.md: "Line | Result", the
  line as code so nothing typed turns into formatting) and CSV for
  spreadsheets (*.csv: RFC 4180 with a header row, comma, CRLF). The ending
  of the file name decides the kind; a name typed without an ending gets the
  one of the kind chosen in the dialog. Only .txt, .md, .markdown and .csv
  (in any case) count as an ending: "Budget 1.5" saved as CSV is
  "Budget 1.5.csv". When the file is there already, calc asks ("“Budget
  1.5.csv” is there already. Replace it?", "Keep it" or "Replace") before
  it writes: the dialog only asked about the name it saw, and whether the
  system's dialog asks about a name it gave its own ending is not known.
  Replacing a file the dialog already asked about may be asked twice. Since
  0.11.2 Enter is the question's "Replace" and Escape its "Keep it"; an Enter
  still held down from the file dialog (a repeated key) answers nothing. Files are UTF-8 without a byte order
  mark and are written whole or not at all (`Notepad::saveExport`).
- Only a finished result is in the result column (state `ok`). A line that
  is an error, a question, being asked about or half typed (`partial`) has
  none, so a file never holds a number the notepad did not show as final.
  Notes, comments and empty lines stay; empty lines at the end are left out.
- A result the AI fallback read and a result calculated with exchange rates
  carry a note ("AI read as: …", "ECB rates of Nov 11, 2026", with
  ", offline" or ", outdated"): in parentheses behind the result in text,
  and as a third column "Note" in Markdown and CSV, which is only there
  when a row has a note.
- In CSV a field that starts with `=`, `+`, `-`, `@`, a tab or a carriage
  return gets an apostrophe in front, so a spreadsheet shows "+ 20 %" as
  text instead of running it as a formula. Calc's own minus sign "−" is not
  affected.
- Under the notepad a line says what happened ("Copied with results",
  "Saved as notes.csv", or "Could not save “notes.txt”: …" in the error
  colour) until the notepad is typed in again.

### Sheets (G154, since 0.10.0)

The notepad holds several sheets, shown one at a time; one Notepad object
keeps them all (`Notepad::sheets`, `currentSheet`, `switchSheet`,
`addSheet`, `renameSheet`, `closeSheet`, `sheetIsEmpty`).

- Tabs at the left of the bar above the notepad, one per sheet, then "+".
  The tab of the sheet shown is bold with an accent line under it. Tabs
  that do not fit scroll sideways inside their strip (drag or wheel); "+"
  and "⋯" stay in view, and the tab shown is brought into view. A long title
  is shortened on its tab (in full on hover). Down to 320 × 500 nothing
  overlaps.
- "+" or Ctrl+T adds an empty sheet at the end and shows it, titled
  "Sheet N" with the smallest N no sheet has. At most 20 sheets ("+" is then
  disabled).
- A click on a tab, Ctrl+PgUp (the sheet before) and Ctrl+PgDn (the next
  one) switch; the keys go round at the ends.
- Rename: double-click on the tab, or "⋯" → "Rename sheet …". A small popup
  with the title chosen; Enter or "Rename" takes it, Escape or "Cancel"
  keeps the old one. Line breaks and runs of spaces become one space, the
  ends are trimmed, at most 40 characters are kept; an empty title keeps the
  old one.
- Close: "⋯" → "Close sheet" or Ctrl+W. A sheet with text in it is closed
  only after a popup asked ("Close “…”? Ctrl+Shift+T brings it back while
  calc is open.", "Keep it" /
  "Close sheet", Escape keeps it, and since 0.11.2 Enter closes it, unless
  the key is one held down); an empty one (spaces and empty lines
  only) closes at once. The last sheet cannot be closed (the menu item is
  disabled, Ctrl+W does nothing). Closing the sheet shown shows the next
  one, or the one before at the end.
- Reopen (since 0.10.2): Ctrl+Shift+T brings back the sheet closed last, at
  the place it had (or the end), with its title, text, "this time" answers
  and cursor, and shows it; pressed again, the one closed before. Only
  sheets with text are kept, the last 20, for this run only (not in the
  session file: a closed sheet is meant to be gone, a restart makes it so).
  With 20 sheets open, or none waiting, it does nothing. Since 0.10.3 the
  "⋯" menu has it too, "Reopen closed sheet", enabled only while a sheet
  waits and fewer than 20 are open. Restoring a saved state (at start)
  forgets the sheets closed before it.
- Save all (since 0.10.2): "⋯" → "Save all sheets as …" (with two sheets or
  more) writes one Markdown file: per sheet with text, in the order of the
  tabs, "## title" (Markdown's own characters escaped) and the table "Save
  as …" writes for it; a name without .md/.markdown gets ".md". The sheets
  not shown are calculated for it as they would show, but without the AI:
  an export sends nothing out, so a line only the AI reads has no result
  there. The sheet shown stays as it is; nothing is switched. When the file
  dialog closes, the keyboard goes back to the notepad, unless a question
  opened right after it (a file of that name exists) has it (since 0.10.3).
- The popups keep the keyboard while open: nothing is typed into the
  notepad behind them, Escape closes them, and the window's shortcuts
  (Alt+1 …, F1, Ctrl+H, the sheet keys) are off meanwhile. The sheet keys
  work in Standard mode only, and not behind help, the navigation pane or
  the history sheet.
- Every sheet has its own text, names (a name defined on one sheet does not
  exist on another), "this time" answers and cursor position. The "always"
  answers, the AI cache and the settings are the same for every sheet. Only
  the sheet shown is calculated; a sheet shown again is calculated anew.
- A switch finishes no line: the line being typed on the sheet left does not
  go to the AI or into the history, and is still being typed when its sheet
  comes back (the cursor stands in it again). Leaving it then counts as on a
  single sheet. A line finished just before a switch (Enter, then Ctrl+T at
  once) still goes into the history. A line of the sheet left that waits
  for the AI's answer does not go into the history when the answer comes.
  Undo does not reach across a switch (the editor's text is set anew).
- A finished line that never got an answer in this run (a sheet restored
  from the session file and shown for the first time) is asked about when
  its sheet is shown, as the lines of the sheet shown are at start.
- Coming back from another mode or starting calc puts the cursor at the end
  of the sheet shown, as before sheets; a switch puts it where it was on
  that sheet.
- "Copy with results" and "Save as …" take the sheet shown; "Save as …"
  suggests the sheet's title as the file name (`/ \ : * ? " < > |` and
  control characters become "-", leading dots go).
- Session file (version 2): `notepad` is
  `{sheets: [{title, text, choices, cursor}], current}`; `choices` are the
  "this time" answers by line text, `cursor` a position in `text`. Read
  leniently: an entry that is not an object is left out, an empty title gets
  a free "Sheet N", a cursor is kept within the text, `current` within the
  sheets. A version 1 file (0.9.0 and before, `notepad: {text, choices}`)
  opens as one sheet "Sheet 1" with nothing lost, and is written back as
  version 2. A file of a newer version is moved aside to
  `session.json.broken` as before; so is a version 2 file opened by a calc
  that knows only version 1, so going back to an older calc loses no sheet
  (it starts with an empty notepad, the sheets stay in the .broken file).

### Sheets in the other modes (0.12.0, G210 to G213)

Simple, Scientific, Programmer, Date calculation and Finance have sheets as
the notepad has (the user's choice: "every mode its own tabs"). A sheet is
a list of finished calculations, not a calculator of its own: the number,
a calculation going on and the fields belong to the mode, and switching
sheets changes none of them (a calculation finished after a switch goes
into the sheet shown then). `SheetList` holds one mode's sheets,
`ModeSheets` all of them (QML: `sheets.simple`, …, `sheets.converter`).

- Above the page: the tabs, "+" and "⋯" (`SheetBar.qml`), as in Standard
  (tabs scroll sideways, the tab shown is bold with an accent line, a long
  title shortened on its tab). Under them the calculations of the sheet
  shown (`SheetTape.qml`), oldest at the top, the newest at the bottom and
  in view, "2 + 3 = 5" with the result at the right (Programmer adds the
  number base, "42 DEC"); an empty list says how calculations come in. The
  list is as many rows high as the page has room for besides its keys
  (Simple, Scientific: one row per 200 pixels of page height, 1 to 4;
  Programmer, with six rows of keys: one per 250, 1 to 4; Finance and the converter: one per 220, 1 to 3; Date: the room
  left under the result). A right-click on a calculation: "Copy" (the line
  "2 + 3 = 5") and "Delete".
  By keyboard (audit R36): the "⋯" menu (F10) has "Go to the
  calculations" last; it puts the keyboard on the newest entry, framed in
  the accent, named "Calculation 3 of 3: 9 + 1 = 10". ↑ ↓ Home End choose,
  the Menu key or Shift+F10 opens its "Copy"/"Delete" menu (named
  "Calculation"), Delete deletes it, Esc or Tab gives the keyboard back to
  where typing goes; every other key goes on there as before. A calculation
  finished meanwhile leaves the mark on the entry it was on (0.17.0).
- What comes in: Simple, Scientific and Programmer take every calculation
  that is complete where Windows completes a history line
  (`calculationDone` of the engines; "=" and a finished run of functions):
  Simple's into Simple's sheet shown, Scientific's into Scientific's,
  although they share the engine; notepad lines into neither. A binary
  result of Programmer is padded to whole groups of four as in the display
  ("101 + 1 = 0110"). Date, Finance
  and the converter have no "=": "Add to list" in the bar, Ctrl+Enter, Enter
  (Date and the converter: only while the window's key handler has the
  keyboard, not a date field or list, whose Enter opens it; Finance: Enter
  in a field) and copying the result (Ctrl+C, the display's "Copy", the
  converter's Ctrl+Shift+C) put the calculation shown in
  (`ModeSheets::keep`). Nothing without a result, and never the same as the
  last one again. Date: "From Monday, November 30, 2026 to Thursday,
  December 24, 2026 = 3 weeks, 3 days (24 days)" or "Monday, November 30,
  2026 + 1 year, 2 days = Thursday, December 2, 2027" (− for Subtract).
  Finance: "Loan payment: Loan amount 12000, Annual rate (%) 0, Term
  (years) 2 = Monthly payment 500.00", the fields as typed in their order
  (an empty optional one left out, compound interest with "Compounding
  Monthly"), the further results as the note, and the inputs kept with it.
  Converter: "5 km = 3.107 mi" (the field typed into first; the unit's
  symbol, else its name); currencies note the date of the rates.
- Keys: "+" or Ctrl+T, Ctrl+W, Ctrl+Shift+T, Ctrl+PgUp/PgDn, rename by
  double-click or "⋯", close with the question when the sheet has
  calculations, at most 20 sheets, closed sheets with calculations kept for
  this run: all as in Standard ("Sheets"). In Scientific Ctrl+T and
  Ctrl+Shift+T are the sheet keys now instead of Windows's tanh and atanh
  (the user's choice "exactly as in Standard" goes first); tanh and atanh
  stay on the trigonometry key. The keys are off behind help, the
  navigation pane, the history sheet and a popup; there Ctrl+T, Ctrl+W and
  Ctrl+PgUp/PgDn do nothing at all (0.12.1, F-015: before, Ctrl+T behind the
  history sheet reached the engine as tanh).
- F10 (0.12.1, F-015) opens the "⋯" menu of the sheet or list in every mode
  (Standard too); arrows and Enter choose. Not behind help, the navigation
  pane, the history sheet or a dialog.
- "⋯": "Copy with results", "Save as …" (Text, Markdown, CSV as in Standard,
  with the column titles "Calculation | Result | Note"; enabled while the
  sheet has calculations), "Save all sheets as …" (Markdown, "## title" and
  the table of every sheet with calculations), Finance's "Include plans"
  (a check; then each finance calculation's year-by-year plan follows the
  table: in text as indented columns under "1. <calculation>", in Markdown
  as a table under "**1. …**", in CSV as rows after an empty line, the plan
  worked out again from the kept inputs), "Rename sheet …", "Close sheet",
  "Reopen closed sheet". What became of a copy or save stands under the
  list until the list or the sheet changes ("Saved as …", errors in the
  error colour). "Save as …" suggests the sheet's title, "Save all" the
  mode's name. "Save all sheets as …" is enabled only when a sheet has
  calculations (in Standard: text), never for an empty file (0.12.1, F-013).
  A kept currency conversion notes "Updated <date>, offline" or ", outdated"
  like the notepad's export (F-012).
- The converter has no sheets but one list, "Recent conversions", the last
  50 (`SheetList` with kind "converter"); its "⋯" has "Copy with results",
  "Save as …" and "Clear the list". Ctrl+T and the other sheet keys do
  nothing there.
- At most 500 calculations a sheet, the oldest go first. The session file
  (version 3) keeps `sheets: {simple: {sheets: [{title, entries: [{expression,
  result, note, calculation?, inputs?}]}], current, withPlans?}, …,
  converter: …}`, read leniently like the notepad's.
- The history sheet of a narrow window starts below the number (it used to
  start at 30 % of the window height, at most 60 % now), so the number
  stays in view although the sheets above moved it down.

The Windows immediate-execution engine (CalcEngine with `scientific = false`)
is shown again since 0.11.0, as Simple mode.

### Dates in the notepad (0.13.0, E16, G233)

`src/notepaddates.cpp`, with the Date mode's rules (`DateCalc::addDuration`,
`subtractDuration`, its long date format and its day text). A date plus or
minus days, weeks, months or years (also several: "today + 1 year 2
months", "today + 1 week - 1 day", the duration first: "6 weeks + today")
is a date ("today + 6 weeks" → "Friday, December 25, 2026"); a date minus a
date is a number of days ("tomorrow - today" → "1 day", "yesterday -
tomorrow" → "-2 days"). Dates are today/heute, tomorrow/morgen,
yesterday/gestern (counted from `RateTable::today()`; past midnight the
notepad recalculates by itself within a minute, 0.13.0), the names of date
lines, dates with dots, day.month.year ("24.12.2026", "1.2.2026"; no
question, since a grouped number has three digits after each dot, a month
at most two; the user's choice, 02.12.2026), and typed dates the user
answered "a date" for: "2026-12-24 - 10
days", "24/12/2026 - 10 Tage" or "1/2/2026" are asked about first as
before (date or calculation), since they could be a subtraction or a
division. A typed day its month does not have ("2026-02-31", "31.02.2026") is
refused: "“2026-02-31” is not a date". Month ends are kept ("2026-01-31 + 1 month" → February 28).
"read as" shows the dates the words stand for ("2026-11-13 + 3 days"). A
word alone stays a note ("Heute" as a heading). Parentheses around one
date alone change nothing ("(2026-12-24) + 1 day", "(heute) + 3 Tage").
Since 0.14.0 (G248 to G250, the user's choice of 05.12.2026, the model
Soulver): "übermorgen" (+2) and "vorgestern" (−2) are words for a day like
"morgen". A weekday is a date: "nächster/nächsten/kommenden Freitag",
"next/coming friday" is the next one after today (on a Friday the one a
week on); "letzter/letzten/vorigen/vergangenen Freitag", "last/previous
friday" the last one before today; "diesen Freitag", "this friday" and the
full name alone between operators ("Freitag + 1 Woche") today or else the
next one. Short names ("Mo", "Fr", "mon", "fri", …) only after such a word,
since "so", "do", "mi" or "sun" alone are words or units. "in 3 Tagen", "in
1 Jahr 2 Monaten", "in 3 days" are today + the duration, "vor 3 Tagen" and
"3 days ago" today − the duration ("read as": "2026-11-13 + 3 days"); they
go on like any date ("in 3 Tagen + 1 Woche"). Such a phrase is one date
wherever it stands ("24.12.2026 - in 3 Tagen" is the days to that day;
"read as" puts it in brackets among other operands), also in parentheses
("(nächster Freitag) + 1 Tag"). Only where an operand stands: "5 km in m"
and "1 Tag in h" stay conversions, "in 3 Tagen Zahnarzt" a note. A name the
file defines that is spelled like a weekday stays that name. A weekday alone in a line
stays a note like "heute"; "nächster Freitag" or "in 3 Tagen" alone show
the date. The number of days may have its thousands grouped, read as in
every other line ("heute + 1 000 Tage"; "heute + 1.000 Tage" asks first,
since 0.17.0). A saved line with any of these words counts from today when the
file is opened (`NotepadDates::countsFromToday`).
Not supported: "am Freitag", "day after tomorrow", converting a difference
("… in weeks"), and a date with a time. A difference line keeps its
number of days for names below. After midnight every line is calculated
again with the new day (also lines above the one changed). A date from the
history goes into a line as day.month.year ("25.12.2026"). A typed date
outside the Date mode's range (1601 to 9999) gives "Date out of Bound".

### Open a file, formula templates (0.13.0, E14, E15, G231, G232)

- "Open …" in the notepad's "⋯" menu and `Ctrl+O` (Standard only; in
  Scientific `Ctrl+O` stays cosh) open a text or Markdown file as a new
  sheet named after the file (`src/notepadimport.cpp`). Over 1 MiB, over
  5,000 lines (each calculated line costs about 2 ms, so up to about 9 s
  to open; the user's choice), not valid UTF-8, or
  not a regular file (a named pipe, a device): a note says why and nothing
  opens. No-break spaces become spaces and line or
  paragraph separators (U+2028, U+2029) line breaks, as the editor hands
  the text back, so the first keystroke does not make the lines look
  changed. calc's own exports (text,
  Markdown, "Save all sheets") come back as the typed lines without their
  results; CSV is not read back (it opens as text). A column beside a
  line calc asks about is taken off only when one answer gives exactly
  that result ("1,000  7" keeps its 7), and a date or a number of days
  beside a date line that counts from today (a word for a day in it, or
  the name of such a line above) is taken off even when "today" has moved
  on since; fixed dates give the same on every day, so there only calc's
  own result is taken off ("24.12.2026 - 23.12.2026  999 days" keeps its
  999 days). The column must be of the kind the line gives (a date beside a line that gives a
  date, days beside one that gives days; "24.12.2026  14 days" keeps its
  14 days). A note with the word "rates" marks calc's column only beside
  a line that calculates with exchange rates. A line that uses such a line,
  by name or as the line above ("Preis × 2", "+ 19 %", "Summe"), has another
  result than the saved one too: since 0.17.0 its column is taken off when
  it is of the kind of its result now (the same unit, or both plain
  numbers). Below a line the AI read ("AI read as: …") any column that begins with a
  number is. Trying the answers goes through the sheet each time, so the
  tries of one file have a budget (`NotepadImport::MaxAnswerTryLines`,
  500,000 lines gone through; 1,000 to 5,000 rows with a question each
  open in 5 to 6 s, before: 2,000 rows 66 s); a row beyond it keeps its
  column. Lines that came from a
  file are never sent to the AI until they are changed (compared by text,
  kept in the session).
- "Insert template …" in the same menu offers eleven everyday calculations
  (`src/notepadtemplates.cpp`: price per unit, markup in percent, discount,
  split a bill with tip, hourly wage, percent change, rule of three,
  interest for one year, margin in percent (0.13.1: the share of the
  price; found by "margin", "Marge"), …) in a list filtered by every word typed (title
  and German and English keywords); ↑/↓ choose, Enter inserts, Esc closes
  without a change. The template is a block of its own (0.13.1, review
  F-011): an empty line takes it, with an empty line added to text right
  above or below; otherwise it goes after the block with the cursor (the
  lines up to the next empty line), after an empty line. So no result
  already in the sheet changes: no "+ 5 €" carries on from the template and
  no "sum" adds it up. One `Ctrl+Z` takes it back.
  A name of the template that the sheet has already (in any case, defined
  or used) gets a number there ("price2"), so no line of the sheet reads
  the template's value.
  Every template calculates without an error in an empty sheet.

## Simple mode (CalcEngine, `scientific = false`; since 0.11.0)

The keypad calculator that Standard was until 0.3.0, under a name of its
own (mode "simple", title "Simple"; `SimplePage.qml`).

- Immediate execution, as in Windows's Standard mode: an operator carries
  out the one before it, so 2 + 3 × 4 = shows 5 when × is pressed and then
  20 (Scientific: 14). No parentheses; 16 digits.
- The page: the expression line and the number, the memory row (MC MR M+
  M− MS, and M▾ while the side pane is not shown) and the 6 × 4 pad, row by
  row: % CE C ⌫ / 1/x x² √x ÷ / 7 8 9 × / 4 5 6 − / 1 2 3 + / ± 0 . =.
  % is Windows's percent: with × or ÷ waiting x % is x / 100, with + or −
  it is that share of the first number. A run of functions before % goes
  into the history and the sheet with its own value ("√(16) = 4"; until
  0.16.0, as ported from the Windows code, "√(16) = 0.04"), and a second %
  replaces the first one's result without an entry: a deliberate step away
  from the port (0.17.0).
- It shares the engine object with Scientific and the notepad: the number
  shown stays on a switch between Simple and Scientific, and the memory and
  the history are the same list in both. Every switch of the window's mode
  drops a calculation still waiting for its second number
  (`CalcEngine::dropPending`), also between modes that leave `scientific`
  as it is (Simple and the notepad, Programmer, …).
  History entries recall as in Scientific; the History key, the side pane
  from 640 px on, Ctrl+H, Ctrl+Shift+D, Ctrl+C, Ctrl+V and the right-click
  menu on the number work as there.
- An error ("Cannot divide by zero") stays in the mode it happened in:
  switching to any other mode clears it (`dropPending` again), as leaving
  Scientific always did.
  Otherwise the notepad, which shows no error of the engine, would have its
  history entries and memory keys greyed out. A number without an error
  stays on a switch.
- Keys: digits, . or ,, + − * /, Enter or =, Esc (C), Delete (CE),
  Backspace, F9 (±), % (percent), R (1/x), @ (√x), Q (x²), Ctrl+M P Q R L.
  Scientific's letters and parentheses do nothing.
- In the navigation pane it is the second entry under "Calculator", right
  under Standard. Its key is Alt+6: it came after the other modes had
  theirs, and those stay as they are. `Session::modes()` holds "simple", so
  calc opens in it again; an older calc that reads "simple" opens in
  Standard.
- Down to 320 × 500 every key is inside the window and none overlaps.

## Scientific mode (CalcEngine, `scientific = true`)

Same engine with precedence (×÷ before +−, xʸ highest, mod with ×÷), open/close
parentheses (`(`, `)`, `openParens` int property, Windows shows the count on
the `(` key), 32 digits, and the extra commands below.

The × may be left out beside a bracket, in Programmer too: "2 (", ") 2" and
") (" are the × key with its precedence, so 1 + (2) 3 = is 7 and 10 − (2 + 3)
4 = is −10. It works after every key that leaves a number (digits, point, ±,
functions, π, e, rand, MR, Programmer's bit keys): −5 (2 + 3) = is −25,
π (2) = is 2π. After "=" a "(" starts anew, and ± without a number does
nothing. Both are deliberate steps away from the port of the Windows code
(0.17.0): until 0.16.0 ") 2" forgot what waited before the bracket, and "("
dropped the number before it after ±, π, e, rand and MR.

The extra commands:

`cube`, `cuberoot`, `pow` (xʸ, binary), `root` (ʸ√x, binary), `pow10` (10ˣ),
`pow2` (2ˣ), `log`, `ln`, `exp` (eˣ), `logy` (logᵧx, binary: x logbase y),
`abs`, `fact` (n!), `pi`, `e`, `mod` (binary), `rand`, `floor`, `ceil`,
`dms` (→dms), `degrees` (→deg), `F-E` (toggle scientific notation display),
`EE` (Windows "exp" key: enter an exponent, `1 EE 3` = 1000; shows `1.e+3`
while typing), `sin cos tan sec csc cot`, inverses `asin acos atan asec acsc
acot`, hyperbolic `sinh cosh tanh sech csch coth`, inverse hyperbolic `asinh
… acoth`, `angle` (cycles DEG → RAD → GRAD; property `angleUnit` "DEG"/"RAD"/"GRAD").
Trig in degrees gives exact values at multiples of 90° (sin 180 = 0,
cos 90 = 0, tan 90 = "Invalid input"); a trigonometric function of a value
at or beyond 1e+100 is "Invalid input", as in Windows (sin, cos, tan and
their reciprocals already from 2^256 in magnitude, see below).

The number a value stands for (since 0.7.0). mod, floor, ceil, n!, →dms,
→deg, ln, log, logᵧ, the inverse functions with an edge at 1 (sin⁻¹, cos⁻¹,
sec⁻¹, csc⁻¹, cosh⁻¹, sech⁻¹, tanh⁻¹, coth⁻¹), + and − (also M+ and M−) and
the reduction of degree and gradian angles act on the number a value stands
for, not on its binary rounding (`Real::denoised`, `Real::decimalRemainder`,
`Real::decimalSum`): 0.9 ÷ 0.3 →dms is 3, sin⁻¹ of cos 60° × 2 is 90, ln of
tan 45° is 0.
One rule decides, in this order:
1. A whole number below 2^256 in magnitude is exactly that number, however
   long: 2^200 mod 7 = 4, (10^61 + 7) mod 10 = 7, 50! mod 7 = 0, sin(2^140)
   in DEG = sin 256°. So is a value whose stored bits are, written out, a
   decimal of at most 77 digits: (10^60 + 0.5) mod 7 = 1.5.
2. A value of magnitude 2^256 (about 1.16e77) or more has lost its last
   digits. Mod and the DEG/GRAD reduction of it give "Invalid input",
   whatever its history, a typed 1e99 included (3^200 mod 7, 2^256 mod 7,
   1e99 mod 7, sin 1e99, tan(10^99 + 90)); floor and ceil return it
   unchanged.
3. Any other value that agrees with a decimal of at most 40 significant
   digits in its first 60 significant digits is that decimal: tan 45 floor
   = 1, 3.3 ÷ 0.3 floor = 11, (100000.3 − 100000) × 10 floor = 3, 1 mod 0.1
   = 0, 10^70 mod 0.3 = 0.1. Otherwise it is used as stored, as in 0.6.4
   ((1/3)·10^40 mod 7 = 1.3333333333333333333333333333333). Typed numbers
   stand for what was typed (2.9999999 floor = 2).

+ and − add decimals and whole numbers up to 10^70 exactly and round once
(10^20 + 0.1 − 10^20 − 0.1 = 0, 10^60 + 1 − 10^60 = 1); in any other sum a
rest below 10⁻⁶⁰ of the larger operand is rounding noise and 0 (√2 + √3 −
√2 − √3).

Known and accepted limits: a value that differs from a short decimal only
beyond its 60th significant digit counts as that decimal (1 + 10⁻⁶¹ ceil = 1
and its ln 0; (10^40 + 10⁻²⁵) mod 7 = 4); a value that is neither whole nor a
short decimal and is very large next to the divisor can show wrong last
digits, as in 0.6.4 (2^250 × 0.1 mod 7 = 4.400390625, true 4.4); a product of
decimals between 2^255 and 2^256 is rounded to a whole number that may be off
by one (8.9 × 10^76 mod 7 = 1, true 2, as in 0.6.4); a divisor that is no
short decimal can leave the divisor instead of 0 (1 mod (1 ÷ 3) = 0.333…, as
in 0.6.4). A mod whose quotient needs more than 65536 bits (about 10^19728) is
"Invalid input". The rules depend only on the stored value, so a value
restored from the session behaves the same. In DEG and GRAD the angle is
reduced exactly modulo 360 / 400 before it is converted. In RAD the sine of a
whole number below 2^256 is right to the last digit (sin 10^65 = −0.638973…);
of any other value a sine or cosine below 10⁻⁷⁵ of the angle is rounding noise
and 0 (sin(π × 10^60)), from 10^73 on such an angle is "Invalid input", and
from 2^256 on every angle is.

The clear key (since 0.7.0) follows Windows's IsInputEmpty, as on the
Programmer page (`CalcEngine::inputEmpty`): it reads CE while the last
typed entry has not been cleared, even when the display shows 0 (after
2 + 3 =, after 5 − 5 =, after the "(" in 5 + (), or while a number other
than 0 is on the display (π), and C once CE, C or a fresh start has cleared
the entry and the display shows 0. Pressing CE and then C always clears
everything; 5 + 37 CE 4 = keeps the 5 + and gives 9.

### Fraction and prime factors (0.13.0, E13, G229, G230)

In the Function menu: `frac` ("a/b", key `F`) shows the number as a
fraction when one with a denominator of at most 1,000,000 matches every
digit shown (continued-fraction convergents on the 256-bit value): "7 ÷ 12
=" → "7/12", negative "-7/12"; pressed again (or any other key) the
decimal comes back. Whole numbers stay as they are ("2 ÷ 3 × 3 =" → "2").
Otherwise the number stays and the expression line says "No simple
fraction" (π). The view changes nothing in the engine: the next key
calculates with the full value. `primes` (`Shift+F`) writes the
factorisation of a whole number from 2 to 10^18 into the expression line
("360 = 2³ × 3² × 5", "97 is prime"; trial division, Miller-Rabin and
Pollard rho with 128-bit products, under a second near 10^18); 1, 0,
negative, non-whole and larger numbers get a note saying what it works
for. The note stays until the next key. Ctrl+C in the fraction view copies
the fraction ("7/12"); Ctrl+V of such a fraction in Scientific takes its
value as MR takes the memory, so a calculation begun stays ("5 +", paste
"-7/12", "=" → 4.4166…); Simple and Standard refuse it (review F-014,
the user's choice). What the view copies comes back: up to 32 digits above
the bar, up to 7 below, no grouping (the copy has none, and a lone comma
is a decimal comma in calc). Over an error message the paste ends the
error first, as a pasted number does.

## Programmer mode (ProgrammerEngine)

64-bit two's-complement integers with a word size (`wordSize` 64/32/16/8,
QWORD/DWORD/WORD/BYTE; Windows cycles on click). Values are truncated
(sign-extended) to the word size. `radix` 16/10/8/2 picks the input base;
digits not valid in it are in `disabledCommands`. Properties `hex`, `dec`,
`oct`, `bin` (grouped: hex/bin in groups of 4 with spaces, dec with commas,
oct in groups of 3) are always all visible. `bits` (QVariantList of
`wordSize` bools, index 0 = least significant) for the bit-toggling keypad,
`toggleBit(int)`. A switch to a larger word keeps the sign of every number
of the calculation and of the memory, not only of the one shown (0.17.0, a
deliberate step away from the port of the Windows code): −100 + in DWORD,
then QWORD 50 = gives −50, and a −5 stored in DWORD is −5 after a restart,
which begins in QWORD. The line above shows its numbers in the new word size
at once: FF + in BYTE reads FFFFFFFFFFFFFFFF + in QWORD, 200 + reads −56 + in
BYTE (Windows leaves them, so that "FF + 1 =" shows 0); back in the larger
size they are what was typed. Precedence like Windows programmer mode; brackets nest
25 deep as in Scientific, and a key that would need more is refused. Commands:
digits `0`–`9`, `A`–`F`, `+ - * /` (integer division truncating toward zero),
`mod` (the % key), `and or xor not nand nor`, `lsh rsh` (Windows: Lsh/Rsh,
binary operators: `5 lsh 2 =` → 20), `negate`, `(`, `)`, `CE`, `C`, `back`,
`=`. `shiftMode`: "arithmetic" (default), "logical", "rotate" (circular),
"rotatecarry" (rotate through carry). In the rotate modes the shift keys are
RoL/RoR and, as in Windows, unary: they rotate the shown value by one bit at
once (`5 RoL` → 10, expression `RoL(5)`). Division by zero → "Cannot divide by
zero". Memory as above (own list). The clear key reads CE or C by Windows's
IsInputEmpty. Keys: see "Keyboard map".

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
3 "About equal to" strings in other units, like Windows; they follow the
result field's digit rule, so from 1e15 on they are written in e-notation
with at most 16 significant digits (1 J ≈ "6.241509074460763e+18 eV").
Data uses decimal (kB = 1000 B) and binary (KiB) units as Windows does.

A minus pressed before the first digit (since 0.8.0) is the sign of the
number about to be typed: in Temperature, ± and then another category and
back to Temperature and 5 gives −5 (the categories in between show 0). The
minus of a number already typed is dropped where negative values make no
sense, as in Windows (Temperature 5 ±, Length, Temperature shows 5); a
digit typed in another category or a switch of field drops a waiting minus.

Copying: Ctrl+C copies the field typed into (`copyText()`), Ctrl+Shift+C
(since 0.8.0) the converted value in the other field (`copyConverted()`),
both without grouping ("1,234" could be read back as 1.234 where the
comma is the decimal sign). A right-click on either value (since 0.8.0)
opens a menu with Copy and Paste: Copy copies that value the way Ctrl+C or
Ctrl+Shift+C would, Paste puts the clipboard into the field clicked, as
typing after a click there would.

Paste (Ctrl+V; since 0.7.0) reads the clipboard with the same number rule as
Scientific (`NumberText::plain`): "1.234,56" and "1,234.56" are 1234.56,
"1,234,567" and "1.000.000" group thousands, a single separator is the
decimal sign ("2,5" = 2.5, "1,234" = 1.234; so "1,000" is 1). Only in a
currency without decimals (yen, won) does a single separator before exactly
three digits group thousands (since 0.17.0: "¥1,500" is 1,500 yen, not 1;
"0,500" is still a decimal). An exponent is
written out ("1.5e3" = 1500, "25e-2" = 0.25) only when the number then fits
the 15-digit input ("1e15" is refused). A minus is accepted only where
negative values are allowed (Temperature). A currency sign must name the
field's currency: in Currency € only for Euro, £ for British Pound, $ only
for US Dollar, ¥ only for Japanese Yen ("$5" is refused in a CAD field); in
every other category a currency sign is refused ("€5" into Length). A
refused paste leaves the value as it was.

Currency: every currency of the shared rate table (see "Exchange rates")
that libqalculate does not mark "(obsolete)", about 150, sorted by name;
amounts rounded to ISO 4217 minor units (JPY 0, KWD 3, else 2), Bitcoin 8,
precious metals 6. Properties `ratesDate` ("Updated Nov 11, 2026", the older
date of the two currencies shown), `ratesStatus` ("" or a short note like
"Offline — showing rates from Nov 11, 2026" or "No exchange rates yet — check
the connection"; since 0.10.0 also "Outdated — no newer rates since Nov 11,
2026" when the sources answer but the rates of the pair shown are outdated,
see "Currencies" under FreeText). Never silently show nothing. Default pair
EUR → USD.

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

These two are the only addresses calc contacts for rates (the AI fallback,
when switched on and given a key, adds OpenRouter). Each answer is cached in
`$XDG_STATE_HOME/calc` (`rates.json`, the file 0.4.0 wrote, and
`rates-market.json`) with its download time; a source is fetched at start
and when Currency is opened if its cache is older than 24 h, and checked
hourly while calc runs. The hour is counted on the wall clock (0.13.0,
`RateTable::checkClock`, looked at once a minute): a QTimer counts only the
time the machine is awake, so after a suspend the check came up to an hour
late. A clock set back counts as a check due, measured against the minute
check before (not only against the last hourly one). The same minute check emits
`dayChanged()` when the date moved on; the converter reads its note under
the rates again ("Outdated — …"), and the notepad recalculates, so
"today" lines and "outdated" notes follow midnight without a key pressed.
A broken answer changes nothing and is not cached.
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
  `ai.enabled`, on by default, off for a run when the file or the switch
  cannot be read, see "Settings"; `ai.model` may name another model).
- **What goes out:** the line's expression part with every number FreeText
  reads replaced by N1, N2, … (`Ai::mask`), plus the names of earlier lines
  the line uses (never their values). Since 0.8.0 clear number words,
  German or English, are numbers too and become placeholders the same way:
  "zwei mal dreißig" goes out as "N1 mal N2", "zweihundertdreiundzwanzig
  Euro plus 5" as "N1 Euro plus N2", "twenty-three percent of 80" as "N1
  percent of N2" (compounds, "zweieinhalb" and, since 0.17.0, "eineinhalb"
  and "anderthalb" included); the placeholder
  stands for the numeral (30, 223, 23) and is checked like a typed one. A
  count ends its number: "dreimal fünf Euro" goes as "N1mal N2 Euro" (3
  and 5); "zweieinhalb tausend" is one number, N1 = 2500; a minus glued to
  a number word at the start of the line goes with it ("-eins kg" as "-N1
  kg"; after a list's dash and a space, "- eins von 5 Geräten", "eins"
  stays wording). Number words that calc cannot read as one number, or as
  two clear ones, keep the line home (see "Not sent at all" below). A
  word that is no amount there stays wording: the article ("ein Eis für 3
  Euro"), a noun or verb of the same spelling ("die Elf zahlt 30 Euro",
  "200 g Mehl sieben", "gib acht auf 5 Euro"), part of a longer word
  ("zweite Rate", "drei-Zimmer-Wohnung"), a clock time ("halb drei",
  "fünf vor zwölf"), a vague amount ("ein paar hundert Euro"), each only
  on its own: a number word beside one ("halb drei fünf Euro", "ein paar
  hundert fünf Euro") or glued to a sign ("dreimal/2 Euro") keeps the
  line home, and the names of the notepad. (0.6.0 to 0.7.0 sent number words as typed.)
  Since 0.17.0 the same holds for number words in capitals ("FÜNFHUNDERT
  EURO") and for those with a capital inside a sentence: above twelve
  always ("Achthundert Euro"), up to twelve only right before a unit, a
  currency or a percent ("Vier Stunden", but "eine Vier in Mathe"). A
  number typed with its thousands apart ("12 500 €", see FreeText) is one
  placeholder and goes back into the answer as 12500; groups of three digits
  calc does not read as one number ("10 000,500", "12  500") keep the line
  home.
  Other words go as typed, and so do the unit spellings with a digit
  m2, m3, km2, cm2, cm3, mm2, mm3, dm2, dm3 and CO2, in any case and
  wherever they stand ("BMW M3" too); "²" and "³" go out only directly after
  a letter (m², cm³). Not sent at all (`Ai::clean`; "not sent to the AI:
  digits calc cannot hide"): a line with any other digit FreeText does not
  read as a number ("A4711", "Q3", "hunter2", "１２３", a name like "Konto2",
  a typed "N7"), with a number sign that is not a digit (vulgar fractions
  such as ½ ¾ ⅓, circled or parenthesised numbers, Roman numerals, digits
  outside the Basic Multilingual Plane such as 𝟏, superscript and subscript
  digits), with ² or ³ after a number, a placeholder or a space ("10³",
  "²²³³"), or (since 0.8.0) with number words calc cannot read as one
  number or as two clear ones ("zehn zwanzig", "zwei fünf mal 3", "5
  hundert Euro durch 4", "zwei Komma fünf mal 3", "zwei,fünf mal 3",
  "zwei-drei Leute zu 5 Euro", "fünf und zwanzig Euro plus 3", "one point
  five times 3"). Names: only the names calc itself reads in the line are sent,
  the longest first; a name inside a longer one ("Miete" in "Miete Juni") is
  not a use of it, and a spelling that is one of calc's words ("m" with the
  name M) is not the name. Only to
  `https://openrouter.ai/api/v1/chat/completions`, user agent "calc", no
  cookies, no redirects, with `provider.only` set to the allowed providers
  (`Ai::allowedProviders()`: none with seat, parent or servers in China, none
  with unknown server locations except Mistral, an EU company; Together left
  in 0.10.3; sources in `tools/ai-bench/providers.json`),
  `allow_fallbacks: false`, `require_parameters: true` and a strict JSON
  schema `{understood, expression}`. Time limit 8 s.
- **Checks before calculating:** the answer must be the agreed JSON; every
  placeholder must be used and no other (`Ai::unmask`); numbers of the
  model's own are read the way FreeText reads them and must each be one of
  the constants 0.5, 1–10, 12, 24, 30, 52, 60, 100, 365, 1000, 1024, 3600
  ("4e6", "3,7", ".37", "N1.5", "3 7", digits in words are refused). The
  answer may contain no comment ("#", "//") and no "=", and calc's own
  label, name or comment syntax in it is refused, so an answer never names
  a line. It must use exactly the names sent with the line, each of them,
  as those names when calculated ("e" for a name E is Euler's number and
  fails: "name … not used", "name … not sent"). A name defined as a plain
  percentage ("Rabatt = 15 %") is sent and checked like any other name;
  an answer that divides it by 100 or marks it as a percent again ("Preis
  * Rabatt / 100", "Preis - Rabatt%") is refused, since the model sees only
  the name. A placeholder must come back as sent ("N01" is refused).
  Signs: a minus typed before a number is that number's sign when nothing
  that can be calculated stands before it, or when it has a space on one
  side only ("500 Euro -200 Euro", "Konto 5 -3"); between two amounts a
  minus with spaces on both sides or on neither subtracts ("80 € - 25 %",
  "80€-25%"). A number typed with its sign must stand in the answer every
  time as that signed number: "-N1" at the start, after "(", "*", "/", "^"
  or a subtracting "-", optionally in parentheses ("N2 - (-N1)", "N2 +
  (-N1)", "N2 * -N1"). Refused ("minus before N1 lost"): subtracting it
  without its sign ("N2 - N1"), adding it with "+-", negating it twice
  ("-(-N1)", "- +-N1"), abs() around it, and a negative number of the
  model's own ("* -1", "(-1)"). Since 0.8.0 also the square root of an even
  power of it, which is abs() again, in any spelling calc reads
  ("sqrt((-N1)^2)", "√((-N1)²)", "Wurzel aus ((-N1)^2)", "((-N1)^2)^0.5",
  "sqrt(-N1 * -N1)"); the root of a sum of squares, a distance, stays
  allowed ("sqrt((-N1)^2 + N2^2)"). A power of an even power counts as a
  root whenever calc calculates its exponent to no whole number
  ("((-N1)^2)^(2/4)", "((-N1)^2)^(0.5 * 1)", "((-N1)^2)^(1/3)" are refused;
  "((-N1)^2)^(4/2)" is a plain even power and allowed).
  Discounts (since 0.8.0): a minus right before a percentage that ends the
  line or stands before a separator (",", "?", "."), after money or a
  number ("Jacke 80 € −20%", "Jacke N1 € −N2%" as sent), subtracts. The
  answer must then take the percentage off ("N1 EUR * (1 - N2%)", "N1 EUR
  - N2%", "N1 EUR - N1 EUR * N2%", "N1 * (100 - N2) / 100"); adding it,
  multiplying by it alone or dividing by it ("N1 EUR * N2%", "N1 EUR / (1 -
  N2%)") is refused. calc also calculates the answer with trial numbers:
  the percentage must come off exactly the amount before it, so an answer
  that adds the factor instead of multiplying by it or counts the amount
  twice ("N1 + (1 - N2%)", "N1 EUR + N1 EUR * (1 - N2%)") is refused, as
  is one that takes it off more than that amount ("(N1 EUR + N3 EUR) *
  (1 - N2%)" for "Jacke N1 € −N2%, Versand N3 €", where "N1 EUR * (1 -
  N2%) + N3 EUR" is right). With more after it ("Jacke N1 € −N2% Rabatt", "Kurs
  N1 € -N2% +N3%"), in parentheses ("Jacke N1 € (-N2%)") or after a unit
  that is no money ("Wert N1 kg -N2%") the minus is a sign as before.
  Percent twice: a percent together with a
  division by 100 (also "/ (100 + …)", "* 0.01", or percent written as a
  word: percent, pct, Prozent) in the same term of the sum, and any "100%",
  are refused ("percent divided by 100 twice"). "/ 100" is a price per
  hundred units, and no second division, only when a mass, volume or
  length calc knows follows the 100 directly ("EUR / 100 g") and no percent
  stands before the "/", closing parentheses aside; anything else after the 100 ("to EUR", a currency,
  an unknown word such as "Stück") leaves it a second hundredth. Money per
  year: an answer that divides by a year in any spelling calc reads ("/ 1
  year", "/ Jahr", "per year", "pro Jahr") is refused unless a time
  multiplied in the same term outside the divisor takes the year back ("N1
  EUR * N2% * N3 month / year"; a time inside a parenthesised divisor does
  not) or the result is converted to a rate per time ("to EUR/month"). It
  is accepted when the divided amount is clearly no money: calc reads its
  unit as a unit and cannot convert it to euros (km, kg, L, kWh, m³ …), or
  the answer converts to a target that is no currency ("to kW"). Currency
  codes in any case, currency words, currency signs, a plain number and
  names count as money. Since 0.8.0 a unit that cancels out ("* s / s",
  "* km / km", "* kWh / J") neither takes the year back nor makes the
  amount no money: "N2 EUR * N1% / 1 year * s / s" and "N2 * N1% / year *
  km / km" are refused. Since 0.8.0 a number or placeholder before the year
  in the divisor divides like "/ (N3 year)" ("N1 EUR * N2% / N3 year",
  "/ 2 year" are refused), and a time takes the year back only when the
  term's times cancel exactly ("N1 EUR * N2% / year * N3 year" is
  accepted; "/ year * N3 month * N3 month" and "/ 1 year * 1 s / 1 s / 1 s"
  are refused). The bench (`--ai-bench`, `--ai-rejudge`) judges
  with these same checks. Money per month or week is not refused. The line
  with the numbers put back must be read by FreeText and libqalculate like
  a typed one (unknown words are refused as always), and only a complete
  reading counts ("ok", never "partial"). The typed line's "this time"
  answers apply to the AI's line. Anything else leaves the line "not
  understood" with a reason; a wrong number is never shown for a failed
  check. Not checked: units, conversion direction, swapped operands or a
  wrong operator.
- **On screen:** the result as usual; the info bar says "AI read as: …" in
  the accent colour, and the button "AI ✓" puts calc's own line in place of
  the sentence (one undo step per removal and insertion) and carries the
  line's "this time" answers over to it. While asking, the
  result column shows "…" and the info bar "asking the AI…".
  Since 0.6.1 the result column also shows, wherever the cursor is, what the
  AI made of each line, smaller and pale, left of the result: "AI 240 EUR *
  19% =" for a line it read, otherwise a short note ("asking the AI",
  "AI: no calculation", "not sent to the AI", "AI reading failed",
  "AI error 404" (the HTTP status), "AI error: <reason>", "AI took too
  long", "no AI key"). A narrow column shortens it in the middle; a
  shortened note shows in full on hover. Numbers are never elided.
  Since 0.6.4 the result column is a fixed third of the notepad (by click);
  it no longer follows what is in it. A result too wide for it is written
  smaller. (A column following the results rewrapped the line being typed
  whenever its result came, went or widened.) The cursor bar is drawn from
  positionToRectangle(cursorPosition), asked again whenever the text may
  rewrap: Qt's TextEdit does not signal a new cursorRectangle after a
  rewrap, and the style's cursor stayed behind until the next key.
- **Failures:** no key, key not accepted (401), offline, OpenRouter limit
  (402, and since 0.17.0 a 403 that speaks of a limit, the key's own; any
  other 403 shows its reason, "AI error 403: …"),
  too slow, a broken answer, no provider list: the line stays "not
  understood (reason)" with the detail ("AI error 404: No endpoints found …",
  "AI error: no allowed providers"); the same wording is not asked again in
  this session by itself. The rest of calc is never affected.
- **Ask again (since 0.8.0):** a line whose answer was rejected ("the AI's
  reading did not work"), whose answer was "no calculation", or whose
  request failed shows a button "ask again" in the info bar beside the
  reason, also with the cursor in the line. One click sends the masked
  sentence once more (`Notepad::askAgain`), one request per click and one
  click at a time; nothing is sent again without it. Editing the line or
  switching the AI off before the request goes out takes the click back,
  and the earlier outcome stays remembered until a new answer is there; a
  new answer replaces it. A line that may not go out ("not sent to the AI")
  has no button, and neither has any line while there is no OpenRouter key
  (a click then sends nothing; the remembered outcome stays on screen, and
  the button comes back with a key).
- **Cache:** readings by masked wording (and names) in
  `$XDG_STATE_HOME/calc/ai-cache.json` (owner only, dropped when the model
  changes); "19 % MwSt auf 240" and "7 % MwSt auf 300" share one answer. The
  file holds no typed numbers. Only readings are cached: a model's "no
  calculation" holds for the running session only and is dropped from older
  files when they are read. Each entry has an order counter; at most 2,000
  entries, the newest are kept.
- **Key:** in the keyring with the attributes app=calc key=openrouter
  (`secret-tool store --label='Calc OpenRouter key' app calc key openrouter`
  stores the same), entered in the settings dialog (hidden field), never in
  a file, never shown. Enter in the empty field does nothing; only "Remove
  key" removes it (`Notepad::removeAiKey`). Since 0.17.0 the keyring is
  looked in from another thread, because a locked one answers only once the
  user has unlocked it (`Notepad::KeyStore::MayBlock`): typing and the
  window go on, a line that needs the key shows "asking the AI…" and goes
  out when the key is there, and the settings say "asking the keyring…".
  The key is looked up again before each line goes out and when the settings
  open, so a key removed in another window (or with `secret-tool`) is not
  used again and one saved there is found. A line that went without a key is
  asked about once a key is found, but looks for one again only after it was
  typed in. Saving and removing a key still wait for the keyring. Quitting
  does not wait for it. A line that is gone or being typed again by the time
  it could be sent (the certificates are read before the first request) is
  not sent, nor sent a second time. After "too many requests" (429)
  calc tries once more after a second, only for that same request.
- **Settings dialog:** it takes the keyboard when it shows: Esc closes it,
  typing and Ctrl+V go into the key field only, the window's shortcuts
  (Alt+1 … Alt+4, F1, Ctrl+H, Ctrl+C/V) are off and the notepad is blocked
  behind it. An Alt combination types nothing into the key field; AltGr
  characters (@, €) type as usual, and since 0.8.0 so does a printable
  character typed with Ctrl and Alt together, which is how some layouts
  deliver AltGr (control characters and Meta combinations still type
  nothing). Its text says what goes out, as above. Since 0.8.0 it says
  under the switch when the settings could not be saved (see "Settings").
- **Measuring models:** `calc --ai-verify-list tests/ai/sentences.tsv`
  checks that every expected calculation of the test list works;
  `tools/ai-bench/bench.sh ROUND` runs `calc --ai-bench` for each model of
  `tools/ai-bench/models-ROUND.txt`; `tools/ai-bench/summarize.py` sums up
  hits, wrong results, declines, latency and cost;
  `calc --ai-rejudge FILE.jsonl` judges measured answers again with today's
  checks (nothing goes out); `tools/ai-bench/analyze.py` sorts the misses by
  cause and works out combinations of models from the measured answers.
  Both judge an answer with the notepad's own checks (numbers, names, typed
  minus, no label, name or comment).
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
days: "434 days", same: bool}` ("Same dates" when equal; negative order is
swapped). `add(QDate from, bool subtract, int years, int months, int days)` →
QDate (month arithmetic clamps to the month's last day, like Windows). Long
date text via `formatDate(QDate)` → "Thursday, November 12, 2026". Dates run
from January 1, 1601 to December 31, 9999, as in Windows.

The date picker's header reads « ‹ Month Year › » (since 0.7.0). « and »
step a year, ‹ and › a month. Clicking the title shows a page of 20 years to
pick from, where ‹ and › step 20 years and « and » 100 years. Every step
stops at the allowed range. Clicking a year shows that month of the chosen
year. The picker always opens in the month view. The day the keys act on
goes along with every step made with the mouse (0.17.0; a day the month does
not have becomes its last), so Enter picks in the month shown.

Date calculation has no keys of its own (`DateCalc::handleKey` takes none):
dates are picked with the mouse or, since 0.8.0, with the keyboard through
the page's tab stops (see "Keyboard map"). Ctrl+C copies the difference
text ("1 week, 3 days") or the result date; Ctrl+V does nothing here.

## Finance (Finance)

calc's own mode (Windows has none), gate G159: one page with a list of four
calculations; the user fills in fields and reads the result. Entry "Finance"
in the navigation pane under "Calculator" right after "Date calculation";
Alt+5. `Session::modes()` holds "finance", so calc opens in it again; the
fields themselves are not saved.

`Finance` (src/finance.*) has static, QObject-free functions on `Real` (never
double) and a model the page binds to (`calculation`, `fields`, `inputs`,
`compounding`, `ok`, `reason`, `mainLabel`, `mainValue`, `rows`,
`assumption`, `planHeader`, `plan`; `setInput(key, text)`, `clear()`,
`clearShown()`, `copyText()`, `planText()`). Nothing is rounded until it is
shown.

- Since 0.10.2 "Clear fields" (under the fields) and Ctrl+Shift+Backspace
  empty the fields of the calculation shown (compound interest: also back to
  yearly); what was typed for the other calculations stays. The keyboard
  goes to the first field.
- Since 0.10.2 a loan, savings plan or compound interest with a result shows
  its plan year by year under the result: loan Year, Interest, Repayment,
  Balance; savings and compound interest Year, Interest, Balance. It is
  worked out period by period on the balance (loan: the monthly payment
  before rounding), each value rounded only when shown; a term that ends
  within a year has a last, shorter year, and a balance under half a cent
  shows as 0.00. A "Total" row closes it with the same values as the rows
  above the plan (Total interest, Interest earned, the final amount), so
  the two always agree; a sum of the rounded yearly values may differ by a
  cent. "Copy plan" copies it tab-separated with plain numbers ("4701.84")
  and a header line, for a spreadsheet. Depreciation has no plan.
- Since 0.10.3 the plan's columns have fixed widths (the first as wide as its
  widest text, the others equal), so the rows line up; an amount too long
  for its column is shown smaller, down to half the size, and wraps only
  beyond that. While the number of years stays the same, a key typed in a
  field only changes the texts of the cells, it does not build them anew.
  The page has a scroll bar when it is taller than the window, and a mouse
  wheel notch moves it three lines, as in the notepad and the lists.
- Since 0.10.4 every row of the plan is at least as high as its text at
  full size, and an amount shown smaller stands on the same line as the rest
  of its row; an amount that still wraps makes its row taller. Since 0.11.2
  a row whose amounts are shown smaller is no higher than the others (each
  cell is as high as what it draws; before, such a row was twice as high).
  Bringing a field reached with Tab into view never scrolls past the
  ends of the page.
- Since 0.11.3 the keyboard is in the first field of the calculation shown
  when the page is entered (Alt+5, the navigation pane, calc started in
  Finance; `FinancePage.focusFirstField`, called by `focusForMode` in
  Main.qml), so an amount can be typed at once; the cursor is behind what
  the field holds. Before, it was on the window's key handler and the first
  field was three Tabs away. F1 opens the help from a field; "?" is typed
  there as any character. Where the keyboard goes after a click beside the
  fields is unchanged (the key handler).
- Since 0.11.3 a window with room for both (26 + 2 + 22 times the font size
  and 32 px of margins: 632 px at 12 px) has the plan year by year to the
  right of the fields and the result, from the top of the page and up to
  1.25 times as wide as the fields; the line of assumptions stays under the
  result. Beside a plan longer than the window the fields, the result and
  the assumptions stay where they are and only the plan scrolls, as long as
  they fit into the window themselves. A narrow window is as before: the
  plan under the result, the assumptions last. Without a plan the right
  side stays empty.
- Since 0.11.4 the plan's titles (Year, Interest, …) stay at the top of the
  page once they are scrolled past, each over its column, in the wide and
  in the narrow window, as long as rows of the plan are below them.

- Compound interest: Starting amount, Annual rate (%), Years, Compounding
  (Yearly, Half-yearly, Quarterly, Monthly; default Yearly). Final amount
  P·(1 + r/m)^(m·n) and Interest earned. m·n must be a whole number of
  periods ("With yearly compounding the years must be whole"; "The years
  must come out in whole quarters (2.1 years are 8.4 quarters)").
- Loan payment: Loan amount, Annual rate (%), Term (years). Monthly payment
  L·i / (1 − (1 + i)^−N), i = r/12, N = 12 · years (L/N at 0 %; the power
  is worked out as exp(N·ln(1 + i)) − 1 through log1p and expm1, here and in
  the savings plan, so a rate however small keeps its digits), Total paid
  and Total interest. The totals use the payment before rounding to cents
  (200000 at 3.5 % over 20 years: 1,159.92 a month, 278,380.66 in all, not
  240 × 1,159.92).
- Savings plan: Monthly deposit, Annual rate (%), Years, Starting amount
  (empty = 0). Deposits at the end of each month, interest monthly at r/12:
  S·(1 + i)^N + D·((1 + i)^N − 1)/i (S + D·N at 0 %), Total deposited (the
  starting amount counts as deposited) and Interest earned.
- Straight-line depreciation: Purchase cost, Residual value (empty = 0),
  Useful life (years), Book value after (years, optional). Depreciation per
  year (cost − residual)/life, Per month (a twelfth of it), and, when the
  last field is filled, "Book value after 3 years".

Each calculation shows one muted line of its assumptions under the result
("Monthly payments, interest charged monthly at one twelfth of the annual
rate; totals use the payment before rounding to cents.").

Fields read what a user types or pastes through `NumberText::plain`
(decimal comma or point, grouping, a currency sign at either end; a rate may
end in %). One rule more than elsewhere: a single `.` or `,` before exactly
three digits ("200.000", "1,250") is thousands in one convention and a
decimal in the other, and a wrong guess here is a wrong loan, so it is
refused: "“200.000” is unclear: type 200000 or 200" (what it says to type
is always read: "1.234" gets "type 1234 or 1.2340"), with any kind of space
and currency signs around it ("200.000 €" from a web page has a no-break
space). Only an amount can be
unclear: a rate and years are at most 100, so there the separator can only
be a decimal ("3.125" % and "7,250" years are read as such). Limits: amounts 0 …
1e15, rate 0 … 100 %, years more than 0 and at most 100, a term, savings
period, useful life and "after" in whole months (7.5 and 7.25 years are
fine, 7.3 is "The term must be a whole number of months (7.3 years are 87.6
months)"); the residual value at most the cost, "after" at most the useful
life. Never a number where calc cannot be sure of it: a field that is
empty, unreadable or out of range shows no result at all, the main line
"—" and the first problem in field order ("Enter the loan amount", "The
annual rate can be at most 100 %"), never 0 or the last number.

Money is shown with two decimals and digit grouping like the rest of calc
("16,288.95", "0.00"): the value in cents is read through `Real::denoised`
(a typed 1.005 is 100.5 cents) and rounded half away from zero, then every
digit is written out, up to the 58 digits the limits allow; a long result
wraps and the page scrolls. Ctrl+C copies the main result without grouping
("1159.92"), also from a field without a selection; with a selection it
copies that. There is nothing to copy without a result. Ctrl+V pastes into
the focused field; outside a field it does nothing.

Keyboard: Tab and Shift+Tab reach the menu button, the calculation list,
each field and the compounding list (the stop has an accent frame, like the
date page); typing goes into the field that has the keyboard, and
`Finance::handleKey` takes no key. Esc closes an open list.

## Keyboard map (Windows Calculator)

Window (every mode): Alt+1 Standard, Alt+2 Scientific, Alt+3 Programmer,
Alt+4 Date calculation (Windows has Graphing on Alt+3 — we skip graphing, so
Programmer = Alt+3, Date = Alt+4), Alt+5 Finance (calc's own mode), Alt+6
Simple (since 0.11.0). The Converter has no key; it is opened
from the navigation pane. F1, or `?` outside the notepad, shows the shortcut
overlay; Esc closes the topmost menu, list or dialog first. Ctrl+H shows the
history in Standard, Simple and Scientific (the side pane's History tab when the
window is wide, otherwise it opens or closes the history sheet). Ctrl+C
copies and Ctrl+V pastes the number outside Standard. Since 0.11.0 Ctrl+V
and Ctrl+H do nothing behind the help or the navigation pane, like typed
keys; the history or memory sheet of a narrow window leaves the number in
view above it, so typing and pasting still reach it there. There is no
Q-to-quit (Q is x² in Windows); Omarchy closes windows with Super+W.
Since 0.8.0 the navigation pane, once open, takes the arrow keys, Enter
and Space (Enter alone, before an arrow, changes nothing).
Alt+0 (audit R31) opens the navigation pane from every mode, at the current
entry, and closes it again (not behind the help or a dialog; it closes the
history sheet first). Chosen beside Alt+1 … Alt+6; no engine uses Alt.
Ctrl+Shift+H and Ctrl+Shift+M (audit R22) open the history (Standard, Simple,
Scientific) or the memory list (also Programmer) as Ctrl+H and M▾ do, with the
keyboard in it on the newest entry: ↑ ↓, PgUp/PgDn (five), Home/End choose;
Enter or Space puts the history entry back (in Standard into the notepad) or
recalls the memory value, and the keyboard goes back; Delete deletes the
history entry or clears the memory value; Ctrl+R, Ctrl+P, Ctrl+Q, Ctrl+L act
on the memory value chosen instead of the newest; Esc closes the sheet or
leaves the side pane's list without clearing the number. Every other key
still reaches the number (the list hands its keys to the key handler first);
in Standard a typed character goes back into the notepad's text, not to the
number, and only from the side pane's list: the narrow window's history sheet
covers the notepad and takes no typing. Ctrl+Shift+M
was an undocumented second MS in Simple and Scientific before.
While the help is open, ↑ ↓, PgUp/PgDn, Home and End scroll it (R28).
The question before closing an unsaved window (R34): the keyboard starts on
"Keep open"; Tab and Shift+Tab reach "Close anyway"; Enter or Space press
the answer with the keyboard, Esc keeps the window; nothing typed reaches the
number behind it. It also keeps the keyboard over the AI settings, and Esc
answers it first (R12).
F6 in the notepad with no question open (audit, package C) moves the keyboard
to the info bar's buttons ("AI ✓", "ask again", the remembered-answer
buttons); Esc or F6 goes back to the text. The sheet menu (F10) ends with "Go
to the calculations": it puts the keyboard on the calculation list under the
keypads, where ↑ ↓ Home End choose, the Menu key or Shift+F10 opens Copy and
Delete, Delete deletes, and Esc or Tab closes it.

Tab stops (since 0.8.0, Converter and Date calculation; Finance too,
see "Finance"; Programmer since 0.16.0, see below): Tab and
Shift+Tab reach the menu button (it opens the navigation pane at the
current entry), the converter's unit lists, and on the date page the date
fields, the calculation choice, Add/Subtract and the Years/Months/Days
lists. The stop with the keyboard has an accent frame. Every key goes to
the window's key handler first, so typed digits still reach the display.
A unit list: the arrows choose, Space or Enter opens it, Tab and Shift+Tab
close the open one with nothing chosen and go on (0.17.0). Characters typed
within a second of each other look for an entry together (0.17.0: "12" in
Years is 12, "mi" in a unit list Miles; before, each one alone, so 12 set 2).
A date field, closed: ↑ a day later, ↓ a day earlier, Space or Enter opens the
calendar; open: the arrows move a day or a week, PgUp/PgDn a month
(Shift: a year), Home/End to the first or last day of the month, Space or
Enter picks. Add/Subtract: ← and → choose. A click on a unit list never
gives it the keyboard.
Something no longer shown never keeps the keyboard (0.17.0): when the bit
keypad, a date field, a list, "Update rates" or the side pane goes (another
choice, another mode or tab, a narrower window), it goes back to where
typing goes, so Enter is "=" again and Delete deletes nothing unseen. The
same holds for a stop or an answer (F6) behind the history or memory sheet.
Since the audit of 07.12.2026 (R23) Programmer has Tab stops too: the menu
button, "Full keypad", "Bit toggling keypad", "Bit shift" and, while shown,
the bits as one stop. Space or Enter presses a key (Enter there is no "=";
the stops hand the keys they do not use up to the key handler, not first).
"Bit shift" opens its flyout, where ↑ ↓ (also ← →, Home, End) move between
the four modes, Space or Enter picks the one reached, Esc closes it with
nothing chosen and Tab closes it and goes on. On the bits ← is the next bit
up, → the next down, ↑ sixteen bits up, ↓ sixteen down (as they are laid
out; never past bit 0 or the word size); Space or Enter toggles the bit
reached, which has the accent frame and is still the one reached when the
keypad comes back. The converter's "Update rates"
(Currency) is a stop too (R44); Space or Enter fetches.

Standard (the notepad): the keyboard types into the text; Enter starts a new
line, Ctrl+C/V/Z copy, paste and undo text, F1 opens help, Ctrl+H the
history, Ctrl+O opens a file as a new sheet (0.13.0), F10 the "⋯" menu.

Simple (CalcEngine with `scientific = false`; until 0.10 this map was built
but not shown) has the first part of the Scientific map: digits, `.`/`,`, `+ - * /`, Enter/Return/`=`, Esc → `C`, Delete → `CE`,
Backspace → `back`, F9 → `negate`, `R` → `inverse`, `@` → `sqrt`, `Q` →
`square`, `%` → `%`, Ctrl+M/P/Q/R/L memory.

Scientific (`CalcEngine::handleKey`; letters by key code, so Caps Lock does
not matter; symbols by the character typed):
- digits, `.`/`,`, `+ - * /`, Enter/Return/`=` equals, Esc → `C`, Delete →
  `CE`, Backspace → `back`, F9 → `negate`, `(` `)`.
- `%` → `mod` (Scientific has no percent key), `R` → `inverse` (1/x),
  Shift+R → `rand`, `@` → `sqrt`, `Q` → `square`, `^` or `Y` → `pow`,
  Ctrl+Y → `root`, `#` → `cube`, `B` → `cuberoot`, `!` → `fact`, `|` →
  `abs`, `[` → `floor`, `]` → `ceil`, `F` → `frac` (the fraction view),
  Shift+F → `primes` (0.13.0).
- Alt+T → `tanh`, Alt+Shift+T → `atanh`, Shift+M → `degrees` (→deg;
  audit R35: Ctrl+T and Ctrl+Shift+T are the sheet keys). Page shortcuts of
  ScientificPage, while the keyboard is on the key handler.
- `S` `O` `T` → sin cos tan, `U` `I` `J` → sec csc cot; Shift for the
  inverse, Ctrl for the hyperbolic, Ctrl+Shift for the inverse hyperbolic.
  Since 0.12.0 Ctrl+T and Ctrl+Shift+T are the window's sheet keys, so
  tanh and atanh come from the trigonometry key or Alt+T / Alt+Shift+T.
- `L` → `log`, Shift+L → `logy`, `N` → `ln`, Ctrl+N → `exp` (eˣ), `G` →
  `pow2`, Ctrl+G → `pow10`, `P` → `pi`, Shift+E → `e` (`E` alone does
  nothing), `X` → `EE`, `V` → `F-E`, `M` → `dms`.
- F3/F4/F5 → DEG/RAD/GRAD.
- Memory: Ctrl+M MS, Ctrl+P M+, Ctrl+Q M−, Ctrl+R MR, Ctrl+L MC.
  Ctrl+Shift+D clears the history.
- AltGr characters count by the character typed (`@`, `[`, `]` on a German
  keyboard); other Alt combinations belong to the window.

Programmer (`ProgrammerEngine::commandForKey`): digits, `A`–`F` (in HEX
only; disabled digits do nothing), `+ - * /`, `%` → `mod`, Enter/Return/`=`,
Esc → `C`, Delete → `CE`, Backspace → `back`, F9 → `negate`, `(` `)`,
`&` and, `|` or, `^` xor, `~` not, `.` nand, `\` nor, `<` `>` the shift
keys of the current shift mode (Lsh/Rsh, or RoL/RoR in the rotate modes).
F5 HEX, F6 DEC, F7 OCT, F8 BIN; F12 QWORD, F2 DWORD, F3 WORD, F4 BYTE (as in
Windows, each word size key carries the size it switches to). Memory:
Ctrl+M/P/Q/R/L as above.

Converter (`Converter::handleKey`): digits (also when typed only as text,
e.g. Shift+digit on AZERTY), `.` or `,` → decimal point, Backspace deletes
the last digit, Delete or Esc clears the entry (Esc first closes an open
unit list), F9 negates in Temperature only. Any key with Ctrl, Alt or Meta
goes to the window: Ctrl+C copies the field typed into, Ctrl+Shift+C (since
0.8.0) the converted value, Ctrl+V pastes. Tab and Shift+Tab: see "Tab
stops" above. F6 (audit R25) switches the field typed into, wherever the
keyboard is on the page (not while a unit list is open), and announces
"Typing in <unit>".

Finance (audit R26, R27): PgUp and PgDn scroll the page by a screenful,
from a field too, never past its ends; Ctrl+Shift+C copies the plan year by
year (what "Copy plan" copies) while a plan is shown.

## Screen readers (0.15.0)

What calc hands to a screen reader (Orca, through Qt's accessibility). The
tests switch accessibility on the way a reader does and record Qt's events
(`tests/test_ui_screenreader.cpp`); Orca itself was not tried.

- **Results are announced** (polite announcements, `Accessible.announce`,
  Qt 6.8+): Simple, Scientific and Programmer say "Display is …" after Enter
  or `=`, and an error when one appears; never for each key, which the reader
  echoes itself. Finance and Date say their result once no key has changed it
  for 0.7 s, and only when it is new. The notepad says the line being typed
  once its result has settled (0.7 s): "Line 2 is 5,000 m", the error
  message, or the question ("What does … mean? Press F6 to answer"); right
  after Enter the line just finished. Only after typing, not when the cursor
  only moves; a line already said is not said again; a line the AI is still
  reading is said when its answer is there.
- **The key handler has a name**: in Simple, Scientific and Programmer the
  keyboard rests on it; it is a pane named after the mode and the number
  shown ("Simple, 42"), taken when the keyboard arrives or the mode changes,
  not with every key.
- **Notepad lines are read with their text**: an error line as "Line 1:
  <message>", a question line with its question, no longer as "⚠" or "?".
- **Questions by keyboard**: F6 in the notepad goes to the answers under it
  (only while there is a question; Programmer's F6 is unaffected, it is
  never in the notepad). ← → ↑ ↓, Tab and Shift+Tab move between the answers
  and "always", Enter or Space answers (on "always": ticks it), Esc or F6
  goes back to the text. Tab in the text still types a tab; no popup is
  used. `Main.restoreKeyFocus` lets the keyboard stay on these keys
  (`questionKey`).
- **"Show as" by keyboard**: the Menu key and Shift+F10 open the menu of the
  line with the cursor, beside its result, on its first entry. Nothing opens
  on a line without a result. F10 menus open on their first entry too.
- **Popups take the keyboard** while open (help, navigation, the flyouts,
  the calendar, the unit list): a `PopupKeys` item in each has the focus and
  a name ("Keyboard shortcuts", "Trigonometry", "Calendar, Sunday, December
  6, 2026", "Navigation, Scientific" for the entry the arrows reach) and
  hands every key on to where keys went before (the key handler, the date
  field, the unit picker), so every key does what it did. On closing, the
  keyboard goes back to what had it, unless something took it meanwhile.
  Menus are named by their title through `MenuList` (Qt takes no
  `Accessible.name` on a Popup or Menu itself).
- **On/off is said**: `CalcKey.toggle` makes a key checkable, checked while
  `on` (default `active`): 2nd, hyp and the trigonometry 2nd, F-E, the
  radix rows and the two keypad keys of Programmer (radio buttons), Keep on
  top. It uses the button's own `checkable`/`checked`, because Qt writes
  those over any `Accessible.checked` when a reader starts listening. The
  day of a date field and the chosen unit in a unit list are `selected`.
- **Audit of 07.12.2026, package C**:
  - A half-typed line is said as "Line 1 so far 1,200", not as a result
    (R47). A line is said again when its sentence repeats for another
    calculation (another sheet, the line typed anew; R48).
  - A sheet switched to (Ctrl+T, Ctrl+PgUp/PgDn, a tab, Ctrl+W,
    Ctrl+Shift+T) is said: "Sheet 2 of 3: Rent", in the notepad and under
    the keypads; the notepad's description names its sheet (R38).
  - "Copied with results", "Saved as …", "Opened …" and why saving or
    opening failed are said (R37); so is what became of Save and Remove in
    "AI for sentences", whose dialog is named and whose key field is
    labelled by the line above it, "OpenRouter key: …" (Qt gives a
    password field no name of its own; R24). A keyring refusing to remove the key says so
    there; an old message is gone when the dialog opens again (R11).
  - "Insert template": the template the arrows reach is said with its
    place ("<title>, 2 of 9"), after typing once the list has settled
    (0.7 s), and "No template matches" when none does (R39).
  - The questions before closing a sheet or replacing a file are what has
    the keyboard, named with the question; the rename field is named
    "Rename sheet" (R40).
  - F6 without a question goes to the buttons of the info bar ("AI ✓",
    "ask again", a remembered answer's "✕"); ← → Tab move, Enter or Space
    uses one, Esc or F6 goes back to the text (R41).
  - The entries of the list under the keypads by keyboard: see "Sheets in
    every mode" (R36); their menu is named "Calculation" (R45).
  - Text from the AI, a server or a file name is shown as text, never as
    markup: the reading under the notepad, the status lines, the tooltips
    of tabs and AI notes (R01, R02, R13); since 0.17.0 also a notepad line
    in the history and above the number, the captions of keys and the
    tooltip of "AI ✓". The kind on the marked
    suggestion is in the text colour (R50).
- **Audit 07.12.2026, package D**: Programmer says "Display is …" only for a
  line closed by "=" (its expression ends with "="; the engine also finishes
  a line after a unary operation or ")" once the next number starts, and on
  CE) (R29). The converter says "5 Meters is 16.404 Feet", from the field
  typed into, once it has settled for 0.7 s, only when new (R30). A failed
  save is said with what it means; the title bar note reads "saving failed"
  and carries that text as its description (R32). The navigation pane names
  Keep on top with its state ("Navigation, Keep on top, off") and the mode in
  use as current, and says "Keep on top on/off" once switched (R33). The
  history and memory lists with the keyboard (Ctrl+Shift+H, Ctrl+Shift+M) are
  a list named after the entry chosen ("History, 1 of 2: " and the entry);
  `Main.restoreKeyFocus` lets the keyboard stay there (`listKeys`) (R22).
  The question before closing is a dialog named by its text (R34). The
  number's menu ("Number") and a history entry's menu ("History entry") are
  named through `MenuList` (R45). The side pane's open tab is `selected`
  (R46).
- **What the arrows reach is said** (audit R42, R23): the open unit list is
  named with the entry reached ("Input unit, Centimeter"); the open
  "Bit shift" flyout with the mode reached ("Bit shift, Logical shift", and
  ", chosen" for the mode in use); the bits with the bit and its state
  ("Bit 5, set"). The "Bit shift" key says the mode in use.
- **The converter's fields by role** (audit R43): the field typed into is
  "Input value …" and checked, the other "Output value …"; the unit lists
  are "Input unit" and "Output unit" the same way, wherever they are.

## Look (UI agent)

Windows 11 Calculator layout, drawn in Omarchy's style: background
`theme.background`, text `theme.foreground`, font `theme.fontFamily`
(JetBrains Mono via fontconfig). A theme without Omarchy's names for its
colours (only the terminal's, as older ones) is read by the rule of
`omarchy-theme-color` (since 0.17.0): light or dark by `mode`, `theme_type`,
a file `light.mode` or the background's brightness, menus on the theme's own
background, `color8` as its grey. Keys like Omarchy shell controls
(fill `theme.controlColor` at `theme.normalFillAlpha`, 1px border
`theme.borderColor` at `theme.normalBorderAlpha`, hover/pressed alphas from
the theme), digit keys slightly stronger fill than function keys, `=` in
`theme.accent` with `theme.accentForeground` text, corner radius
`theme.radius` (sharp by default). Hamburger button top-left opens the
navigation pane with the "Calculator" and "Converter" sections; the mode
title next to it; history/memory pane on the right when the window is wide
(≥ 640 px), behind a history button when narrow. The display number shrinks
its font to fit instead of eliding. Minimum window 320 × 500.
Grey text (`theme.muted`, since 0.12.0, G216; the user's choice "help
automatically") reaches the WCAG contrast of 4.5 : 1 on the window's
background and on menus and lists (`lighter_background`, `theme.surface`):
where the theme's grey falls short, `Theme::readable` mixes it towards the
theme's foreground (towards white or black where even that falls short,
and to the other of the two on a middle grey ground where only that reaches it)
only as far as it takes; where it is enough, the theme's grey stays exactly.
In a black theme #7a7a7a on #1a1a1a (4.05 : 1) becomes about
#828282. The theme's red is not changed.
Wheel (FastWheel.qml, since 0.6.2 also history, memory and notepad): a
touchpad step counts four times, a mouse wheel notch moves three rows.
Since 0.11.2 the view's scroll bar shows while the wheel turns and fades a
few seconds after the last step (the handler sets the bar's `active`: to a
scroll bar, a view whose position is set does not scroll, so until then the
bar showed only under the mouse).

Right-click (since 0.8.0): on the Scientific number and on a converter
value a small menu offers Copy and Paste, which do what Ctrl+C and Ctrl+V
do (see "Converter" for its two fields). The notepad keeps its text
field's own menu, which has both.

Keep on top (since 0.8.0, `KeepOnTop`): an entry under Settings in the
navigation pane keeps calc's window above the others. It is off at every
start (the session keeps what is calculated, not the state of the
window). On Hyprland (`HYPRLAND_INSTANCE_SIGNATURE` set and not empty,
and `hyprctl` there) one `hyprctl --batch` call
makes the window floating and pins it (above the tiled windows, on every
workspace); each step is sent in both the Lua and the classic dispatch
syntax, since Hyprland takes only one of them. Switching it off unpins the
window, which stays floating. Since 0.8.1 opening the navigation pane asks
Hyprland (`hyprctl clients -j`, half a second at most) whether calc's
window (found by its process id) is pinned and shows that, since a
Hyprland shortcut may have pinned or unpinned it; no answer, or no window
of calc's, changes nothing. On X11 the window gets
`Qt::WindowStaysOnTopHint`. Other Wayland desktops give a program no way
to do it: there the entry is disabled, with the tooltip "Only on Hyprland
(with hyprctl) and on X11: other Wayland desktops do not let a program
keep its window on top".

Help (F1, `HelpOverlay.qml`): lists the keys per mode, each list only keys
that work in it: Everywhere (Alt+1 … Alt+6, F1, Esc), Standard (notepad),
Simple (since 0.11.0), Scientific, Programmer, Converter (since 0.8.0 with Ctrl+Shift+C and Tab),
Date calculation (since 0.8.0 the keyboard: Tab, arrows, Space/Enter,
PgUp/PgDn, Home/End) and Finance (Tab, Ctrl+C, since 0.10.2 Ctrl+Shift+Backspace and
"Copy plan"); Standard names Ctrl+Shift+T since 0.10.2. It ends with the line "Calc <version>"
(Qt's application version, "Calc 0.17.0"). "Everywhere" names F10 since 0.12.1;
Standard names Ctrl+O, dates and `calc --eval`/`--quick`, Scientific F / Shift+F
since 0.13.0.

## Corrections (13 Nov 2026)

- Small numbers: the first version of this spec said Windows switches to e-notation after two
  zeros behind the point (0.0001 → 1e-4). That was wrong. ratpak keeps plain notation while the
  leading zeros plus the significant digits fit the precision (0.0001 stays, 1 ÷ 3000 gives
  3.333333333333333e-4). CalcEngine implements the ratpak rule; Real::format keeps the simpler
  rule for its other callers.
- Converter results keep up to 16 significant digits (Windows rounds to max(7, typed digits)), and
  millimetres of mercury use the NIST value 133.322387415 Pa. Both are intentional.
