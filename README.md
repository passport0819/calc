# Calc

![Calc in Standard mode with the history pane](docs/screenshot.png)

A calculator for [Omarchy](https://omarchy.org), modelled on the Windows 11
Calculator: the same modes, keys, keyboard shortcuts and results, drawn in the
current Omarchy theme and following theme changes live.

- **Standard**: step-by-step calculation (`2 + 3 × 4 =` gives 20), memory,
  history, `%`, `1/x`, `x²`, `√x`.
- **Scientific**: precedence and parentheses, DEG/RAD/GRAD, trigonometry with
  inverse and hyperbolic functions, powers, roots, logarithms, `n!`, `mod`,
  F-E notation, 32 digits.
- **Programmer**: 64-bit integers shown in HEX, DEC, OCT and BIN at once,
  QWORD/DWORD/WORD/BYTE, AND OR XOR NOT NAND NOR, shifts and rotations, a
  bit-toggling keypad.
- **Date calculation**: the difference between two dates, or a date plus or
  minus years, months and days.
- **Converter**: currency (ECB reference rates, cached for offline use),
  volume, length, weight and mass, temperature, energy, area, speed, time,
  power, data, pressure and angle.

Numbers are exact decimals (MPFR), so `0.1 + 0.2 = 0.3`.

Calc keeps the history, the memory (Standard/Scientific and Programmer), the
last mode and the converter category when it is closed, in
`~/.local/state/calc/session.json` (`$XDG_STATE_HOME/calc/`), readable by your
user only. Clearing the history or the memory removes it from that file too;
deleting the file starts Calc empty. When two Calc windows are open, only the
first one saves; the second shows what was saved but keeps its own changes to
itself.

## Keyboard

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
