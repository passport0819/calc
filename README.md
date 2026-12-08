# Calc

![Calc in Standard mode: the notepad with its results on the right, the keypad below and the history pane](docs/screenshot.png)

A calculator for [Omarchy](https://omarchy.org), modelled on the Windows 11
Calculator: the same modes, keys, keyboard shortcuts and results, drawn in the
current Omarchy theme and following theme changes live.

- **Standard**: a notepad of calculations above the keypad. Every line shows
  its result as you type, in German or English: `5 kg in lb`,
  `19 % von 340`, `Wurzel aus 2`, `3 Stunden in Minuten`,
  `100 Euro in Dollar`, `5 € + 2,50 $`, `2 kg 500 g`, `3 Mio €`,
  `1:30 h * 3` (4.5 h), `5 € 50`, `100 € + 19 % MwSt`, `10 000 €`. A line
  `Rent = 850` names its result for the lines below (`Rent × 12`). A line
  that starts with an operator carries on from the result above (`+ 20 %`,
  `× 12`, also `prev × 2`), and `Summe` or `Mittel` alone on a line adds up
  or averages the results above it, back to the last empty line. Calc shows
  how it read the line, says "not understood" instead of guessing, says why
  when a line cannot be calculated ("Cannot add 5 kg and 3 m"; cents next
  to dollars; money right beside a unit, as in `45 € Bar`), and asks
  when something can mean two things (`1,000`, `Pfund`, `kb`, `5 in cm`,
  `1/2/2026`), for this line or always. Prices and rates keep the units you typed (`6,5 l/100 km` is
  `0.065 L/km`), watts times hours come out in watt-hours (`2 kW × 3 h` is
  `6 kWh`), single units get a fitting prefix (`0.5 m` is `500 mm`, while
  `5000 g` stays grams), cents from a euro on are shown in euros (`5 ct ×
  30` is `1.50 €`), and `100 km/h in mi` converts only the kilometres
  (`62.1371192237334 mi/h`). The keys write into the line with the cursor.
  A result can be shown another way: `0,75 as fraction` is `3/4`,
  `255 in hex` is `0xFF`, `5 in binary` is `0b101`, `1,5 h as duration` is
  `1 h 30 min`; a right-click on a result offers these and the other units
  of its kind and writes the choice into the line. While a word is typed, a
  small list offers your names, units and functions (Tab takes one). Several
  sheets as tabs above the notepad (`Ctrl+T` new, `Ctrl+W` close,
  `Ctrl+Shift+T` or `⋯` brings the last closed one back, `Ctrl+PgUp`/`PgDn` switch,
  double-click renames), each with its own lines and names. The menu `⋯`
  copies the notepad with its results or saves it as text, a Markdown table
  or CSV, or saves all sheets in one Markdown file; it also opens a text or
  Markdown file as a new sheet (`Ctrl+O`, up to 1 MiB; its lines go to the
  AI only once you change them) and inserts a formula template (price per
  unit, markup, margin, discount, splitting a bill with tip, hourly wage, percent
  change, rule of three, interest, …; type to filter, Enter inserts it as a
  block of its own after the lines at the cursor, Ctrl+Z
  takes it back). Dates calculate too: `today + 6 weeks`, `heute + 3 Tage`,
  `tomorrow - today` (1 day), `24.12.2026 - 10 Tage`, `24.12.2026 - heute`
  (days), and since 0.14.0 `nächster Freitag`, `last monday`,
  `Freitag + 1 Woche`, `in 3 Tagen`, `vor 2 Wochen`, `3 days ago`,
  `übermorgen`; a date such as `2026-12-24 - 10 days` or `24/12/2026` is asked
  about first, since it could also be a subtraction or a division.
  Calculation by [libqalculate](https://qalculate.github.io/), linked in,
  with 40 significant digits; results show 16.
- **Simple**: the classic keypad calculator. Every operation is carried out
  at once, so `2 + 3 × 4 =` gives 20; with `%`, `1/x`, `x²`, `√x`, 16
  digits. It shares the number, the memory and the history with Scientific.
- **Scientific**: precedence and parentheses, DEG/RAD/GRAD, trigonometry with
  inverse and hyperbolic functions, powers, roots, logarithms, `n!`, `mod`,
  F-E notation, 32 digits shown. In the Function menu `a/b` (key `F`) shows
  the number as a fraction (`7 ÷ 12 =` → `7/12`) and back, and `primes`
  (`Shift+F`) its prime factors (`360 = 2³ × 3² × 5`); a copied fraction
  pastes back as its value.
- **Programmer**: 64-bit integers shown in HEX, DEC, OCT and BIN at once,
  QWORD/DWORD/WORD/BYTE, AND OR XOR NOT NAND NOR, shifts and rotations, a
  bit-toggling keypad.
- **Date calculation**: the difference between two dates, or a date plus or
  minus years, months and days, with the mouse or the keyboard (Tab).
- **Finance**: compound interest, loan payment, savings plan and
  straight-line depreciation. Fill in the fields and read the result; the
  assumptions stand on the page, and a field that is empty or out of range
  gives a reason, never a number. A loan, savings plan or compound interest
  also shows its plan year by year ("Copy plan" for a spreadsheet); "Clear
  fields" empties the calculation shown.
- **Converter**: currency (about 150 currencies, Bitcoin and precious
  metals), volume, length, weight and mass, temperature, energy, area, speed,
  time, power, data, pressure and angle. `Ctrl+Shift+C` copies the
  converted value; a right-click on a value offers Copy and Paste.

**Screen readers** (since 0.15.0): results and errors are announced (after
Enter, or once a notepad line or a Finance or Date value has settled), the
keypad modes tell a reader where the keyboard is, popups take the keyboard
and have names, toggles say whether they are on, and notepad questions and
the "show as" menu work by keyboard (`F6`, `Menu` or `Shift+F10`), and so do
the history and memory lists (`Ctrl+Shift+H`, `Ctrl+Shift+M`) and the
navigation pane (`Alt+0`). The converter says its result once it settles, a
failed save is said. Tested
through Qt's accessibility events, not yet with a real screen reader.
Also said: a sheet switched to, a half-typed line as "so far", copying,
saving and opening, and the template the arrows reach. Without a question,
`F6` reaches the notepad's "AI ✓", "ask again" and "forget" buttons; the
calculations listed under the keypads are reached with `F10` → "Go to the
calculations" (`↑ ↓`, `Menu` for Copy/Delete, `Delete`, `Esc`).

**Sheets in every mode** (since 0.12.0): Simple, Scientific, Programmer, Date
calculation and Finance have tabs as the notepad has, each mode its own. A
sheet collects its calculations as a list under the tabs (`2 + 3 = 5`):
every `=` on a keypad, and on the date and finance pages what "Add to list",
`Ctrl+Enter`, `Enter` or copying the result keeps (with its dates or its
inputs). The menu `⋯` copies the sheet with its results or saves it as
text, a Markdown table or CSV, or saves all sheets; Finance can add each
calculation's plan year by year. The converter has no tabs but keeps the
last 50 conversions (`5 km = 3.107 mi`) the same way.

**A further window**: `calc --new-window` (on Omarchy `Super` with the
Calculator key) opens another Calc beside the first, as a scratch pad: it
starts empty and keeps nothing when it closes; the first window keeps
everything.

**Without a window**: `calc --eval "100 € in USD"` prints the result of a
calculation the way the notepad reads it (several lines separated by
newlines work too; the last line's result is printed) and exits 0, or says
why not and exits 1. `calc --quick` asks for a calculation in the Omarchy
menu's text field, shows the result there and copies it on request. Neither
opens a window, touches the saved session, goes online or asks the AI;
exchange rates are the ones Calc fetched last, or before Calc's first
fetch the ones libqalculate ships with, which can be months old. A line the notepad would ask
about (`1,000`, `2026-12-24 - 10 days`) is not guessed: Calc says it can be
read two ways.

**Keep on top** (navigation pane → Settings) keeps the window above the
others: on Hyprland through `hyprctl` (the window floats and is pinned), on
X11 through the window hint; other Wayland desktops do not allow it. It is
off at every start.

Scientific calculates with binary numbers of 256 bits (MPFR, about 77
significant digits) and shows 32, so a typed 0.1 is held as the nearest
binary value, not as an exact decimal. Calc cleans up what that rounding
leaves behind: sums and differences come out as typed (`0.1 + 0.2 = 0.3`),
and mod, floor, ceil and n! work on the decimal a result stands for
(`3.3 ÷ 0.3`, floor, is 11). A number too large for its last digits to be
held (2^256, about 1.16e77, and above) has no remainder and no angle in
degrees: Calc shows "Invalid input" instead of a wrong digit.

## Exchange rates

The notepad and the converter share one table of exchange rates, so they
always agree. Calc fetches it from exactly two addresses, by itself at most
once a day each (further windows take what another window fetched from the
shared cache; a source that failed is asked again an hour later, also when
the laptop slept in between, and the refresh button asks at once), with
plain requests that carry no cookies or identifiers:

- `api.frankfurter.dev`: the ECB reference rates (about 30 currencies; they
  win where both sources know a currency),
- `cdn.jsdelivr.net` (fawazahmed0/currency-api): market rates for all other
  currencies, the source libqalculate itself uses.

Both answers are cached in `~/.local/state/calc/` for offline use; before the
first download Calc uses the rates that ship with libqalculate. Every currency
result shows the date of its rates, or "offline" when their source could not
be reached and "outdated" when working days went by without new ones. libqalculate itself never goes online and
never reads Qalculate!'s own rate files.

## AI for sentences

When the notepad does not understand a line, such as „19 Prozent
Mehrwertsteuer auf 240 Euro“, Calc can ask a small AI model at
`openrouter.ai` to rewrite it into a calculation. The model never
calculates: Calc does, and shows the line the AI wrote beside the result
(„AI 240 EUR * 19% =“) and how Calc read it under the notepad („AI read as:
240 euro × (19 × percent)“). A click on „AI ✓“ puts that calculation in place
of the sentence.

- Only lines Calc does not understand are sent, and only once you leave them.
- Every number is replaced by N1, N2 … before sending and stays on your
  computer: numbers in digits, and since 0.8.0 numbers written as clear
  words too („zwei mal dreißig“ goes out as „N1 mal N2“, „twenty-three“
  as „N1“, „dreimal fünf“ as „N1mal N2“). Other words go as typed (the
  article „ein“, a clock time such as „halb drei“), and so do unit
  spellings with a digit such as m2, m3 or CO2. Names of earlier lines go
  along, their values do not. A line with other digits Calc cannot replace
  (inside a word such as „A4711“ or „Q3“, in a name such as „Konto2“, in
  another script), with number signs such as ½, ① or Ⅻ, or with number
  words Calc cannot read as numbers („zehn zwanzig“, „5 hundert“, „zwei
  Komma fünf“) is not sent at all.
- Requests go only to providers with no seat, parent company or servers in
  China and with known server locations, plus Mistral, an EU company that
  does not publish its server locations (`tools/ai-bench/providers.json`),
  without cookies.
- Readings are remembered by wording in `~/.local/state/calc/ai-cache.json`
  (the newest 2,000, without your numbers). When the AI finds no calculation
  in a line, that holds only until Calc is closed.
- Calc checks every answer before it calculates it (all numbers used, none
  of the AI's own except a few constants, names and minus signs kept, a
  discount such as „80 € −20%“ taken off, no percent taken twice, no
  amount of money quietly divided by a year) and shows "not understood"
  rather than a wrong number.
- When an answer was rejected, the AI found no calculation or the request
  failed, „ask again“ in the info bar sends the line once more: one request
  per click, never without one (and no button without a key).
- You need your own OpenRouter key: navigation pane → Settings → AI for
  sentences. It is stored in the desktop keyring, never in a file. The same
  dialog switches the feature off.

Calc keeps the notepad with all its sheets, the history, the memory (one for Standard, Simple and
Scientific, one for Programmer), the last mode and the converter category when it is closed, in
`~/.local/state/calc/session.json` (`$XDG_STATE_HOME/calc/`), readable by your
user only. Clearing the history or the memory removes it from that file too
(a single history entry goes with its trash button or a right-click →
Delete); deleting the file starts Calc empty. Answers given with "always" and
the AI switch live in `~/.config/calc/settings.json`; if that file cannot be
read, the AI stays off and Calc prints a warning, and if it cannot be
saved, the AI settings dialog says so. Calc and its further windows share
that file: switching the AI off in one window holds for the others before
they send anything, and a further window keeps AI answers in memory only.
If the session cannot be saved (a full or read-only disk), the top bar says
"not saved" in red, Calc tries again every few seconds, and closing asks
before what changed is lost. Calc runs once: starting
it again brings the open window to the front. It saves everything before it
quits, also when it is ended with `kill` or Ctrl+C or its terminal closes.
`calc --version` prints the version (0.16.0); the help (`F1`) ends with it
too.

## Keyboard

In Standard the keyboard types into the notepad (Ctrl+C/Ctrl+V copy and paste
text, Ctrl+Z undoes, Ctrl+H shows the history, F1 opens help). The table is
for the other modes. In Date calculation Tab moves between the dates, lists
and choices; there ↑/↓ move a date by a day, Space or Enter opens the
calendar, where the arrows, PgUp/PgDn (Shift: a year) and Home/End move
and Space or Enter picks; Ctrl+C copies the result. While the AI settings
are open they have the keyboard.

| Keys | Action |
|---|---|
| `Alt+1` … `Alt+6` | Standard, Scientific, Programmer, Date calculation, Finance, Simple |
| `0`–`9`, `.` or `,` | Digits and decimal point (numpad too; in Programmer `.` is NAND) |
| `+` `-` `*` `/`, `Enter` or `=` | Operators and equals (Simple, Scientific, Programmer) |
| `Esc` / `Delete` / `Backspace` | Clear (closes an open menu first) / clear entry / delete last digit; in the Converter `Esc` and `Delete` clear the entry |
| `F9` | Change sign (Converter: Temperature only) |
| `%` | Percent (Simple); Mod (Scientific, Programmer) |
| `R` `@` `Q` | 1/x, square root, square (Simple, Scientific) |
| `Ctrl+M` `Ctrl+P` `Ctrl+Q` `Ctrl+R` `Ctrl+L` | MS, M+, M−, MR, MC (Simple, Scientific, Programmer) |
| `Ctrl+H` | History (Standard, Simple, Scientific) |
| `Ctrl+Shift+H` | History with the keyboard in it: `↑` `↓` choose, `Enter` puts the entry back, `Delete` deletes it, `Esc` goes back; other keys still reach the number in Simple and Scientific, while in Standard a typed character goes back into the notepad's text (from the side pane; the narrow window's history sheet takes no typing) (Standard, Simple, Scientific) |
| `Ctrl+Shift+M` | Memory with the keyboard in it: `↑` `↓` choose, `Enter` recalls, `Delete` clears, `Ctrl+P`/`Ctrl+Q` add to and subtract from the value chosen (Standard, Simple, Scientific, Programmer) |
| `Alt+0` | The navigation pane (Converter, AI for sentences, Keep on top), from every mode; again closes it |
| `Ctrl+O` | Open a text or Markdown file as a new sheet (Standard) |
| `F10` | The `⋯` menu of the sheet or list, without a mouse |
| `F10`, "Go to the calculations" | The keyboard on the calculation list under the keypad: `↑` `↓` `Home` `End` choose, `Menu` or `Shift+F10` opens Copy/Delete, `Delete` deletes, `Esc` or `Tab` closes |
| `F6` | In the notepad: to the answers of a question, or with no question open to the info bar's buttons (Use AI line, ask again, remembered answers); `Esc` or `F6` goes back |
| `F`, `Shift+F` | The number as a fraction and back, its prime factors (Scientific) |
| `Ctrl+Shift+D` | Clear the history (Simple, Scientific) |
| `Ctrl+C`, `Ctrl+V` | Copy and paste the number (Simple, Scientific, Programmer, Converter) |
| `Ctrl+Shift+C` | Copy the converted value (Converter) |
| `Tab`, `Shift+Tab` | To the menu button and the unit lists (Converter; arrows choose, Space or Enter opens) and through the date and finance pages |
| `Ctrl+T`, `Ctrl+W`, `Ctrl+PgUp`, `Ctrl+PgDn` | New sheet, close the sheet, the sheet before, the next sheet (every mode but the converter; in Scientific instead of tanh) |
| `Ctrl+Shift+T` | Bring back the sheet closed last, while calc is open (every mode but the converter) |
| `Ctrl+Enter`, `Enter` | Add the calculation shown to the list (Date calculation, Finance, Converter; `Enter` where no field or list takes it) |
| `Ctrl+Shift+Backspace` | Clear the fields of the calculation shown (Finance) |
| `F1` or `?` | All shortcuts (`?` is typed in the notepad); the arrows, `PgUp`/`PgDn`, `Home`/`End` scroll the list |
| Scientific: `(` `)` `^` `S` `O` `T` `L` `N` `P` … | As in Windows (`F1` lists them) |
| Programmer: `A`–`F`, `F5`–`F8`, `&` `\|` `^` `~` `<` `>` | Hex digits, radix, bitwise operators, shifts |
| Programmer: `Tab`, `Shift+Tab` | To the menu button, the two keypad keys, "Bit shift" (Space or Enter opens it; arrows choose the shift mode, Enter picks) and the bits (arrows choose a bit, Space or Enter toggles it) |
| `F6` | Switch the field you type into (Converter) |
| `PgUp`, `PgDn` | Scroll the page, e.g. to the end of a long plan (Finance) |
| `Ctrl+Shift+C` | Copy the plan year by year for a spreadsheet (Finance) |
| `Alt+T`, `Alt+Shift+T`, `Shift+M` | tanh, atanh, →deg (Scientific) |
| `Tab` to "Update rates" | Fetch new exchange rates (Converter, Currency) |

`Q` is x², as on Windows; close the window with `Super+W`.

## Build, test, install

```sh
bin/build     # build/calc
bin/test      # all tests, offscreen (engines and the real window)
bin/package   # builds the Arch package from the committed state (git archive)
bin/install   # bin/package, then installs it (asks for sudo)
```

The package holds only what is committed and is always built from scratch
(`makepkg --cleanbuild`); its version comes from the committed
`pkgbuild/PKGBUILD`. `bin/package` stops when that file has uncommitted
changes and warns about other uncommitted changes and new files.

`CALC_RENDER_DIR=/some/dir bin/test` also writes PNG renders of every mode.

`bin/ui-probe script.txt` plays a script against the real window without a
screen and prints what the window shows: one instruction per line (`mode
simple`, `type 2+3*4=`, `key F1`, `click key_7`, `restart`, `show`, `texts`,
`expect display text 20`, `shot name` for a PNG; the whole list is at the top
of `tests/test_ui_probe.cpp`). It uses a temporary folder and made-up exchange
rates, so the real calc's session and settings stay untouched and nothing
goes online. The scripts in `tools/ui-probe/` walk through what a version
changed.

## License

Calc's own code is MIT, see [LICENSE](LICENSE). The built program links
[libqalculate](https://qalculate.github.io/) (GPL-2.0-or-later), so the
program and its package are distributed under the GPL-2.0-or-later: whoever
passes them on must offer the source code with them. Behaviour follows the
open-source [Windows Calculator](https://github.com/microsoft/calculator)
(MIT); calc uses none of its names, icons or branding.
