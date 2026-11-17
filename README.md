# Calc

![Calc in Standard mode with the history pane](docs/screenshot.png)

A calculator for [Omarchy](https://omarchy.org), modelled on the Windows 11
Calculator: the same modes, keys, keyboard shortcuts and results, drawn in the
current Omarchy theme and following theme changes live.

- **Standard**: a notepad of calculations above the keypad. Every line shows
  its result as you type, in German or English: `5 kg in lb`,
  `19 % von 340`, `Wurzel aus 2`, `3 Stunden in Minuten`,
  `100 Euro in Dollar`, `5 € + 2,50 $`. A line
  `Rent = 850` names its result for the lines below (`Rent × 12`). Calc shows
  how it read the line, says "not understood" instead of guessing, and asks
  when something can mean two things (`1,000`, `Pfund`, `kb`), for this line
  or always. The keys write into the line with the cursor. Calculation by
  [libqalculate](https://qalculate.github.io/), linked in.
- **Scientific**: precedence and parentheses, DEG/RAD/GRAD, trigonometry with
  inverse and hyperbolic functions, powers, roots, logarithms, `n!`, `mod`,
  F-E notation, 32 digits.
- **Programmer**: 64-bit integers shown in HEX, DEC, OCT and BIN at once,
  QWORD/DWORD/WORD/BYTE, AND OR XOR NOT NAND NOR, shifts and rotations, a
  bit-toggling keypad.
- **Date calculation**: the difference between two dates, or a date plus or
  minus years, months and days.
- **Converter**: currency (about 150 currencies, Bitcoin and precious
  metals), volume, length, weight and mass, temperature, energy, area, speed,
  time, power, data, pressure and angle.

Numbers are exact decimals (MPFR in Scientific, libqalculate in Standard), so
`0.1 + 0.2 = 0.3`.

## Exchange rates

The notepad and the converter share one table of exchange rates, so they
always agree. Calc fetches it from exactly two addresses, at most once a day
each, with plain requests that carry no cookies or identifiers:

- `api.frankfurter.dev`: the ECB reference rates (about 30 currencies; they
  win where both sources know a currency),
- `cdn.jsdelivr.net` (fawazahmed0/currency-api): market rates for all other
  currencies, the source libqalculate itself uses.

Both answers are cached in `~/.local/state/calc/` for offline use; before the
first download Calc uses the rates that ship with libqalculate. Every currency
result shows the date of its rates. libqalculate itself never goes online and
never reads Qalculate!'s own rate files.

## AI for sentences

When the notepad does not understand a line, such as „19 Prozent
Mehrwertsteuer auf 240 Euro“, Calc can ask a small AI model at
`openrouter.ai` to rewrite it into a calculation. The model never
calculates: Calc does, and shows „AI read as: 240 EUR × 19%“ above the result.
A click on „AI ✓“ puts that calculation in place of the sentence.

- Only lines Calc does not understand are sent, and only once you leave them.
- Every number is replaced by N1, N2 … before sending, so only the wording
  leaves your computer. Names of earlier lines go along, their values do not.
  A line with digits Calc cannot replace (inside a word such as „A4711“ or
  „Q3“, in a name such as „Konto2“, or in another script) is not sent at all.
- Requests go only to providers that are not based in China and have known
  server locations (`tools/ai-bench/providers.json`), without cookies.
- Answers are remembered by wording in `~/.local/state/calc/ai-cache.json`.
- You need your own OpenRouter key: navigation pane → Settings → AI for
  sentences. It is stored in the desktop keyring, never in a file. The same
  dialog switches the feature off.

Calc keeps the notepad, the history, the memory (Standard/Scientific and
Programmer), the last mode and the converter category when it is closed, in
`~/.local/state/calc/session.json` (`$XDG_STATE_HOME/calc/`), readable by your
user only. Clearing the history or the memory removes it from that file too;
deleting the file starts Calc empty. Answers given with "always" live in
`~/.config/calc/settings.json`. Calc runs once: starting it again brings the
open window to the front.

## Keyboard

In Standard the keyboard types into the notepad (Ctrl+C/Ctrl+V copy and paste
text, Ctrl+Z undoes, F1 opens help). The table is for the other modes.

| Keys | Action |
|---|---|
| `Alt+1` … `Alt+4` | Standard, Scientific, Programmer, Date calculation |
| `0`–`9`, `.` or `,` | Digits and decimal point (numpad too) |
| `+` `-` `*` `/`, `Enter` or `=` | Operators and equals |
| `Esc` / `Delete` / `Backspace` | Clear (closes an open menu first) / clear entry / delete last digit |
| `F9` | Change sign |
| `%` `R` `@` `Q` | Percent (Mod in Scientific), 1/x, square root, square |
| `Ctrl+M` `Ctrl+P` `Ctrl+Q` `Ctrl+R` `Ctrl+L` | MS, M+, M−, MR, MC |
| `Ctrl+H`, `Ctrl+Shift+D` | History, clear history |
| `Ctrl+C`, `Ctrl+V` | Copy and paste the number |
| `F1` or `?` | All shortcuts |
| Scientific: `(` `)` `^` `S` `O` `T` `L` `N` `P` … | As in Windows (`F1` lists them) |
| Programmer: `A`–`F`, `F5`–`F8`, `&` `\|` `^` `~` `<` `>` | Hex digits, radix, bitwise operators, shifts |

`Q` is x², as on Windows; close the window with `Super+W`.

## Build, test, install

```sh
bin/build     # build/calc
bin/test      # all tests, offscreen (engines and the real window)
bin/install   # builds the Arch package and installs it (asks for sudo)
```

`CALC_RENDER_DIR=/some/dir bin/test` also writes PNG renders of every mode.

## License

MIT, see [LICENSE](LICENSE). Behaviour follows the open-source
[Windows Calculator](https://github.com/microsoft/calculator) (MIT); calc
uses none of its names, icons or branding.
