# Checkpoints

## G159 Finance mode

- Done: `src/finance.{h,cpp}` (engine and model), `src/FinancePage.qml`,
  `src/FinanceField.qml`, wiring in `src/Main.qml`, `src/main.cpp`,
  `src/session.cpp`, `src/HelpOverlay.qml`, `src/resources.qrc`; tests in
  `tests/test_finance.cpp`, `tests/test_ui_finance.cpp` (named so it runs
  after UiTests: the Qt Quick style can be set only once per process), one
  session test, two adjusted expectations in `tests/test_ui.cpp` (help list,
  navigation order); spec section "Finance (Finance)".
- Whole suite green twice in a row: 18 classes, 3495 passed, 0 failed,
  5 skipped each time. Two runs before that failed only speed limits in
  AboveTests, RateTests and SingleWindowTests while the machine was under
  a load of about 15 to 19; those classes passed alone every time.
- Next step: review (CodeRabbit on the unpushed commits).
- Resume: `bin/test` (one class: `CALC_ONLY=FinanceUiTests bin/test`).

## G157 Suggestions while typing in the notepad

- Done: `Notepad::completions(position)` and `Notepad::completionWords()`
  in `src/notepad.{h,cpp}` (lookup only, no calculation); the list under
  the cursor in `src/StandardPage.qml` (an Item, not a Popup; keys in the
  editor's `Keys.onPressed`, closed by `closePopups()` too); one row in
  `src/HelpOverlay.qml`; spec section "Suggestions while typing"; tests in
  `tests/test_completions.cpp` (CompletionTests) and four UI tests in
  `tests/test_ui.cpp` (`notepadSuggests…`), help list test extended.
- Whole suite green twice in a row: 20 classes, 3568 passed, 0 failed,
  5 skipped each time (machine load about 20 in run 1, about 12 in run 2).
- Next step: review (CodeRabbit on the unpushed commits).
- Resume: `bin/test` (one class: `CALC_ONLY=CompletionTests bin/test`,
  the UI tests: `CALC_ONLY=UiTests bin/test notepadSuggestsWhileTyping`).

## G154 Notepad sheets

- Done: sheets in `src/notepad.{h,cpp}` (one Notepad, `struct Sheet`,
  `switchSheet`, `addSheet`, `renameSheet`, `closeSheet`, `sheetIsEmpty`,
  `sheetSwitched`), session version 2 in `src/session.{h,cpp}` (reads 1 and
  2), tabs, "+", rename and close popups in `src/StandardPage.qml`, Ctrl+T,
  Ctrl+W, Ctrl+PgUp, Ctrl+PgDn in `src/Main.qml`, help rows in
  `src/HelpOverlay.qml`; tests in `tests/test_sheets.cpp`, four UI tests and
  an extended help test in `tests/test_ui.cpp`, three session tests in
  `tests/test_session.cpp`; spec section "Sheets".
- Whole suite green twice in a row: 20 classes, 3572 passed, 0 failed,
  5 skipped each time.
- Next step: review (CodeRabbit on the unpushed commits), then merge with
  the parallel notepad branches.
- Resume: `bin/test` (one class: `CALC_ONLY=SheetTests bin/test`,
  `CALC_ONLY=UiTests bin/test sheetsFitAt320`).

## Review round 1 fixes (Antigravity findings on 0.10.0)

- Done: F-001 duration rounded to the shown precision before splitting
  (`src/qalc.cpp`), F-002 "5 in cm" read as inches keeps "5 in" in the
  result menu (`FreeText::Translation::conversionBaseEnd`), F-003 "this
  time" answers follow a menu choice (`Notepad::useShowAs`, wired in
  `src/StandardPage.qml`), F-005 an older rate answer ends "offline" in the
  notepad (`src/ratetable.cpp`), F-004 only .txt/.md/.markdown/.csv count
  as an ending when saving, F-008 desktop entry (finance, no duplicate
  keywords; `desktop-file-validate` clean), F-009 compiler warnings in
  `src/notepad.cpp` and the tests, F-010 the two finance pickers scroll into
  view on Tab. F-006 left as it is (an empty start does not happen: the
  rates bundled with libqalculate are loaded first), F-007 rejected (this
  file belongs in git). Tests first for each, failure seen before the fix.
- `build/triple.sh fix1`: 3743 passed, 0 failed, 5 skipped in each of the
  three runs (in a row twice, all 23 classes at once).
- Next step: CodeRabbit on these fixes only (`--base-commit de7198c`),
  then the Antigravity re-audit.
- Resume: `bin/test` (classes: `CALC_ONLY=ShowAsTests`, `RateTests`,
  `UiTests`, `FinanceUiTests`).

## 0.10.1: Enter takes the suggestion, "Summe in h", retry after the time limit

- Done: Enter takes the marked suggestion like Tab (`src/StandardPage.qml`,
  help row, spec); "Summe in h" / "Mittel in km" (`aboveUse` with the word's
  end, `Names::aboveRest`, spans in `resolve`), so the result menu offers
  units on sum lines too; a line that ran out of its 300 ms is calculated
  once more 2 s after the last change (`Qalc::lastOutOfTime`,
  `Qalc::setTimeLimit` for the tests, `Notepad::retryOutOfTime`, map key
  "outOfTime"). Version 0.10.1. Tests first: `AboveTests::sumWithAConversion`,
  `ShowAsTests::aSumOffersUnits`, new `RetryTests`, changed
  `UiTests::notepadSuggestsWhileTyping`.
- `build/triple.sh v0101`: 3753 passed, 0 failed, 5 skipped in each of the
  three runs (in a row twice, all 24 classes at once).
- Next step: CodeRabbit on this commit, then package 0.10.1, push and
  install after the user's clicks.
- Resume: `bin/test` (classes: `CALC_ONLY=RetryTests`, `AboveTests`,
  `ShowAsTests`, `UiTests`).

## 0.10.1 CodeRabbit fixes

- Done: three CodeRabbit findings on `85b2ea3`, each test first: a name
  that is the whole line ("Summe in Stunden = 3 h") wins over the sum; two
  lines with the same key are both tried again; each sheet shown gets its
  try again (`m_retried` cleared in `showSheet`).
- `build/triple.sh v0101-cr`: see the summary in build/, all three runs green.
- Next step: CodeRabbit on this fix commit only, then package, push and
  install after the user's clicks.
- Resume: `CALC_ONLY=RetryTests bin/test`, `CALC_ONLY=AboveTests bin/test`.

## 0.10.2 sheets (G168, G169)

- Done (uncommitted): `Notepad::reopenSheet` (Ctrl+Shift+T, closed sheets
  with text kept for this run, back at their index), `exportAllText` /
  `saveAllExport` (one Markdown file, `## title` per sheet; sheets not shown
  calculated without the AI under a QSignalBlocker, then the shown sheet is
  recalculated so calc's slots hold its own names again). Menu item
  "Save all sheets as …", help rows. Tests: `SheetTests::reopenBringsClosedSheetsBack`,
  `SheetTests::exportAllSheets`, `UiTests::sheetsRenameAndClose` (counter-check
  without the shortcut fails). All SheetTests green.
- Next step: finance G170 (clear the fields shown), G171 (year-by-year plan).
- Resume: `CALC_ONLY=SheetTests bin/test`, `CALC_ONLY=FinanceTests bin/test`.

## 0.10.2 finance (G170, G171) and version

- Done (uncommitted): `Finance::clearShown` ("Clear fields" key under the
  fields, Ctrl+Shift+Backspace), the year-by-year plan (`Outcome::plan`,
  `planHeader`, `planText`; `FinanceTests::yearlyPlan` against Python decimal
  values, `FinanceTests::clearShownKeepsTheOthers`,
  `FinanceUiTests::clearFieldsAndPlan`; `checkGeometry` lets a key below the
  fold of a scrolling page pass on its sides). Version 0.10.2, SPEC, README,
  help.
- Next step: `build/triple.sh v0102`, CodeRabbit on the change, package.
- Resume: `build/triple.sh v0102`.

## 0.10.2 review

- Done: `608463a` committed (local, not pushed). `build/triple.sh v0102`:
  3,760 passed, 0 failed, 5 skipped in each of the three runs.
- Running: Antigravity `wip` on a clean `git archive` copy of `608463a`
  (scratchpad `review/calc`, 119 of 119 files).
- Next step: check each finding against the code, fix confirmed
  critical/high (test first), then CodeRabbit `--base-commit 608463a`,
  then `bin/package`; push and install only after the user's clicks.
- Antigravity wip report `calc-2026-11-29-wip.json`: 1 high, 1 medium,
  4 low. Fixed in `c3b5503` (F-001 to F-005, tests first; F-001 counter-check
  failed before the fix). `build/triple.sh v0102-fix1`: 3,761 passed, 0 failed
  in each run.
- Running: Antigravity reaudit on `c3b5503`.
- Next step: `agy-review gate`, then CodeRabbit `--base-commit 608463a`,
  then `bin/package`.
- Reaudit `calc-2026-11-29-reaudit.json` (second try, 40 min limit): 4 fixed,
  2 partial, no new findings; gate passed. F-004 rest fixed in `72c3457`
  (test first). CodeRabbit `--base-commit 608463a`: 0 findings.
  `build/triple.sh v0102-final`: 3,761 passed, 0 failed in each run.
- Next step: `bin/package`; push and install after the user's clicks.

## 0.10.4 (rest of the 0.10.3 review)

- Done (uncommitted at the time of the run): F-004 (one id per item in
  `src/StandardPage.qml`, qmllint reports no duplicate id), F-005 (`reveal`
  on the finance page stays inside the content,
  `FinanceUiTests::revealStaysInsideTheContent`), I-001 (plan cells on one
  baseline per row, checked in `FinanceUiTests::planTableLinesUp`), I-002
  (tooltip and help row of the notepad menu name reopening a sheet), I-003
  (shellcheck clean for `bin/*`). Version 0.10.4.
- `build/triple.sh v0104`: 3,770 passed, 0 failed, 5 skipped in each of the
  three runs.
- Next step: CodeRabbit on the commit, `bin/package`; push and install after
  the user's clicks. Then Simple mode (0.11.0): `tests/test_ui_simple.cpp`
  first.
- Resume: `build/triple.sh v0104`, `bin/package`.

## 0.10.4 packaged

- `0e146f5` (CodeRabbit on `73fa278`: 1 minor finding, confirmed and fixed:
  a plan row grows when an amount still wraps). `build/triple.sh v0104-cr`:
  3,771 passed, 0 failed, 5 skipped in each run. Package built from
  `0e146f5` (`pkgbuild/calc-omarchy-0.10.4-1-x86_64.pkg.tar.zst`); makepkg
  needs to run outside the sandbox (inside, `pkgbuild/pkg` cannot be removed).
- Not pushed, not installed: both wait for the user's clicks.

## 0.11.0 Simple mode

- Done: mode "simple" (`src/SimplePage.qml`: the 6 × 4 pad of calc 0.3.0 on
  the engine with `scientific = false`), second entry of the navigation
  pane, Alt+6, `Session::modes()`, help section "Simple", README, SPEC
  ("Simple mode"). It shares the engine with Scientific: number, memory,
  history. Tests first (`tests/test_ui_simple.cpp`, a window of its own
  that opens in Simple: 9 failing before, 11 passing after;
  `SessionTests::simpleModeSurvives`).
- Next step: `build/triple.sh v0110`, then the review by size (a large
  change: Antigravity offered by click, CodeRabbit on the fixes, push as a
  pull request), `bin/package`.
- Resume: `CALC_ONLY=SimpleUiTests bin/test`, `build/triple.sh v0110`.

## 0.11.0 review (Antigravity wip-3)

- Report `calc-2026-11-29-wip-3.json` on `14eac47`: 1 high, 1 medium,
  2 low, no new privacy finding.
- F-001 (high, confirmed): an error from Simple went along into the notepad
  and greyed out its history and memory keys. Fixed: a mode switch clears
  an error of calc (`SimpleUiTests::errorDoesNotFollowIntoOtherModes`,
  failing before).
- F-002 (medium, half confirmed): Ctrl+V and Ctrl+H worked behind the help
  and the navigation pane; fixed
  (`SimpleUiTests::shortcutsWaitBehindHelpAndNavigation`, failing before).
  Typing with the history or memory sheet open is intended (the number
  stays in view above the sheet; `UiTests::memoryListAndItemButtons`).
- F-003 (low): tests added (error state, unit entry not recalled,
  right-click paste). F-004 (low): package description, desktop comment,
  README memory note; the render test was left as it is.
- Next step: `build/triple.sh v0110-fix1`, reaudit with
  `--baseline ~/reviews/calc-2026-11-29-wip-3.json`, CodeRabbit
  `--base-commit 14eac47`, pull request, `bin/package`.

## 0.11.0 pull request #3 (cubic, CodeRabbit app)

- cubic: 3 findings (1 P2, 2 P3), the CodeRabbit app: 1 minor, the same as
  cubic's P2. All confirmed. A calculation waiting for its second number
  survived a switch from Simple to the notepad and back: every mode switch
  now calls `CalcEngine::dropPending` (the number stays, pending work and an
  error go; `CalcEngineTests::dropPendingKeepsTheNumber`,
  `SimpleUiTests::waitingCalculationGoesOnEverySwitch`, failing before).
  `SessionTests::simpleModeSurvives` asserts that "standard" exists; the
  SPEC's keyboard map names Simple instead of a hidden Standard map.
- SonarQube on the pull request: quality gate failed on duplication (28.7 %
  of the new code: the window helpers copied into `tests/test_ui_simple.cpp`).
  Deferred to 0.11.1: one shared helper file for the three UI test files.
- Next step: `build/triple.sh v0110-fix2`, push, wait for cubic, merge,
  `bin/package` again.

## 0.11.1: the saved mode's page only at start, one base class for the UI tests

- `src/Main.qml`: `mode` is `readonly property string mode: session.mode`;
  `setMode()` writes the session only. Before, `mode` started as "standard"
  and was set in `Component.onCompleted`, so the notepad page was built and
  thrown away whenever calc was closed in another mode (I-001 of the review
  of 0.11.0). The page loader has the objectName "pageLoader".
- `tests/uiwindow.h`: class `UiWindow`, the base of `UiTests`,
  `FinanceUiTests` and `SimpleUiTests` (window set-up and tear-down, the
  click and type helpers, `checkKeys`). The window is created with
  `QQmlComponent::beginCreate`/`completeCreate`, so a signal spy counts the
  pages built at start (`m_startPages`); the three "opens in saved mode"
  tests expect 1 (2 before the change, failing in all three classes).
- Totals unchanged: UiTests 88 passed and 1 skipped, FinanceUiTests 19,
  SimpleUiTests 15.
- Version 0.11.1 (PKGBUILD, main.cpp, README, SPEC).
- Next step: `build/triple.sh v0111`, then the push checks. Resume with
  `git checkout v0.11.1 && build/triple.sh v0111`.

## 0.11.2: the UI probe, and three things it found

- `tests/test_ui_probe.cpp` (class `UiProbeTests`) and `bin/ui-probe`: a
  script, one instruction per line, drives the real window offscreen and
  prints what it shows; `shot` writes a PNG. The instructions are listed at
  the top of the test file. `tests/uiwindow.h` got `buildWindow()` and
  `reopenWindow()` (quit and start again from the same folder) for the
  probe's `restart`. The scripts in `tools/ui-probe/` walk through 0.10.3,
  0.10.4, 0.11.0 and 0.11.1 (60 `expect` lines) and run with the suite
  (`UiProbeTests::shippedScriptsPlay`).
- Found with it and fixed, each with a test that failed first:
  the scroll bar stayed invisible while the mouse wheel turned
  (`src/FastWheel.qml` now sets the bar's `active`;
  `FinanceUiTests::pageScrollsWithTheWheel`); Enter did not answer the
  questions "Replace it?" and "Close sheet?" (`src/StandardPage.qml`;
  `UiTests::sheetsRenameAndClose`, a repeated key answers nothing); a plan
  row whose amounts are shown smaller was twice as high
  (`src/FinancePage.qml`; `FinanceUiTests::planTableLinesUp`).
- `UiTests::renderForReview` (only with `CALC_RENDER_DIR`) had been failing
  since 0.10.1: Enter took the suggestion for "Euro". It presses Escape
  first now and also renders Simple and Finance (29 PNGs).
- Tidied: ruff's five findings in `tools/ai-bench/*.py` (same output before
  and after on a made-up input); qmllint's two "id shadows member" (the id
  in `FastWheel.qml` is `handler`, the notepad page's alias is
  `textEditor`).
- Version 0.11.2 (PKGBUILD, main.cpp, README, SPEC).
- Next step: `build/triple.sh v0112`, the privacy check, commit; push,
  package and installation only when the user says so.

## 0.11.3, part 1: the try-out sections 1 to 9 played with the probe, four finds fixed

- Three scripts in `tools/ui-probe/` walk through what 0.10.0, 0.10.1 and
  0.10.2 changed (`0.10.0-notepad.txt`, `0.10.0-sheets.txt`,
  `0.10.0-finance.txt`, 170 checking lines); they run with the suite. The
  probe got `check <target> <javascript>`, `absent <item>` and
  `expectclipboard <text>`.
- Found with them and fixed, each with a test that failed first:
  (1) Ctrl+Z after a choice in the result menu took the typing before it
  along ("5 km" → menu "mi" → Ctrl+Z left an empty line): what a menu, the
  suggestion list or a rewriting key writes is one undo step of its own now
  (`Notepad::writeAsOneStep`, an edit block on the editor's document;
  `UiTests::writtenByCalcIsOneUndoStep`). A replacement is one step, no
  longer two.
  (2) The first arrow down in the suggestion list did not move the mark
  (`UiTests::notepadSuggestsWhileTyping`).
  (3) Behind "as"/"als" the ways to show a result come before the units
  (`CompletionTests::formsAfterAConversionWord`).
  (4) With "a number before 'in' is in inches" answered for always, the
  result menu of a plain number offered lengths
  (`ShowAsTests::alwaysInchesMakesNoNumberALength`).
- Left as it is by the user's choice: Enter takes the marked suggestion also
  when the word typed is complete ("30 min" + Enter gives "30 Minuten").
- Version 0.11.3 (PKGBUILD, main.cpp, README, SPEC).
- Next step: part 2, the Finance page (keyboard in the first field on
  entering; the plan beside the fields in a wide window). Tests are written
  in `tests/test_ui_finance.cpp`, the script is `tools/ui-probe/0.11.3.txt`.
  Resume with `CALC_ONLY=FinanceUiTests bin/test`, then `build/triple.sh v0113b`.

## 0.11.3, part 2: the Finance page takes the keyboard and uses a wide window

- Entering Finance (Alt+5, the navigation pane, calc started there) puts
  the keyboard into the first field of the calculation shown
  (`FinancePage.focusFirstField`, called by `focusForMode` in `Main.qml`).
  `FinanceUiTests::opensInSavedFinanceMode` and
  `::switchesByNavigationAndAltFive` failed first.
- A window with room for both has the plan year by year beside the fields
  and the result (`sideBySide` in `FinancePage.qml`: three parts placed by
  hand in the Flickable, no layout around them); beside a plan longer than
  the window the left part stays and only the plan scrolls (`leftStays`).
  `FinanceUiTests::planBesideTheFieldsWhenWide` failed first;
  `::fitsTheWindow` has a 760x640 row. Script: `tools/ui-probe/0.11.3.txt`.
- Next step: the package (`bin/package`, outside the sandbox), the way back
  in the notes; push only when the user says so.

## 0.11.4: three things noted in 0.11.3, fixed

- The result menu shows every number whole (`StandardPage.qml`, `resultMenu`):
  as wide as its longest entry needs (`entryWidth`, at most the page less
  8 px), then smaller down to 0.7 of the size, then a second line; never
  "…". `UiTests::resultMenuShowsWholeNumbers` failed first.
- A "this time" answer shows at its line as "this line: …  ✕" and is taken
  back there (`Notepad::unanswer`, the `once` flag in a line's `remembered`,
  key `unanswer_<key>` in the info bar). `ReadingsTests::thisTimeAnswerIsTakenBack`
  (new), `UiTests::thisTimeAnswerIsTakenBackByClick` failed first.
- The plan's titles stay at the top of the Finance page while it scrolls
  (`planHead` in `FinancePage.qml`; a row of the plan is the inline
  component `PlanRow` now, used by the table and by the pinned titles).
  `FinanceUiTests::planTitlesStayWhenScrolling` failed first.
- Red before: `build/before-fix-0114.log`. Script: `tools/ui-probe/0.11.4.txt`.
  `docs/SPEC.md` has the three paragraphs ("since 0.11.4").
- Left as it is: the plan's font of 6 px with a loan of ten trillion at
  320 px (an edge of an edge).
- Version 0.11.4 in `src/main.cpp`, `pkgbuild/PKGBUILD`, `README.md` and
  `docs/SPEC.md`; no test names the version.
- Green: `bin/test` 3811 passed, 0 failed, 6 skipped; `build/triple.sh v0114`
  three times the same (3811 / 0 / 6, 26 classes at once in run c).
- qmllint (`/usr/lib/qt6/bin/qmllint`, both versions in the same place): no
  new kind of message, only "unqualified" and the "pragma ComponentBehavior"
  hint as before. It reports fewer than for 0.11.3 (StandardPage 189 warnings
  instead of 243, FinancePage 9 instead of 19); StandardPage now reports
  nothing above line 211, so part of the file seems to go unchecked. Not
  looked into further.
- Next step: `bin/package` outside the sandbox. No push.

## After 0.11.4: qmllint checks StandardPage.qml whole again

- qmllint 6.12 cannot compile a loop inside a binding ("Instruction
  generate_SetUnwindHandler not implemented" with `--compiler warning`) and
  then left 56 warnings of other bindings of the file unreported. The menu's
  `entryWidth` uses `reduce` now, same result; all 243 warnings of 0.11.3
  are back, plus the new lines, all "unqualified". FinancePage's fewer
  warnings are real (the plan row is the component `PlanRow`).
- `UiTests::resultMenuShowsWholeNumbers`, `::resultMenuShowsAs` green;
  `build/triple.sh v0114q` three times 3811 / 0 / 6.
- Ships with the next version; the package 0.11.4 is not rebuilt.
- Next: 0.12.0 (sheets in every mode but the converter, a list of recent
  conversions, more windows), gates G210 to G215.

## The UI probe takes a real theme's colours

- `theme <folder>` in a probe script copies `colors.toml` and `shell.toml`
  of another theme (or of Omarchy's state folder, with the theme in
  "theme/") into the probe's theme folder and reloads it; the next script
  starts in the test theme again. `Theme::reload` is public for it.
  `UiProbeTests::themeComesFromAFolder` failed first.
- No shipped script uses it: a script that names a real theme only plays
  where that theme is.
- `build/triple.sh v0114p` three times 3812 / 0 / 6.

## 0.12.0, package 1: tabs as lists, session version 3, further windows

- `SheetList` (src/sheetlist.*): the tabs of one mode, each a list of
  finished calculations (expression, result, note; Finance also its inputs
  for the plan). Text/Markdown/CSV through `NotepadExport` with the titles
  "Calculation | Result | Note"; "Include plans" writes Finance's plans
  after the table. 20 tabs, 500 entries a tab, 50 for the converter.
- `ModeSheets` (src/modesheets.*): one list per mode; `CalcEngine` and
  `ProgrammerEngine` emit `calculationDone` where a history line is
  complete; `keep(mode)` builds Date, Finance and converter entries.
- Session version 3 with `sheets`; version 1 and 2 open with one empty tab
  per mode. `Session::Kind::Scratch` and `calc --new-window`: no read, no
  lock, no write, no raise; app_id `calc-scratch`.
- Tests first: `SheetListTests` 13 of 13 failed on stubs
  (build/before-sheetlist.log), session/new-window tests failed
  (build/before-session-v3.log); now SheetListTests 15, SessionTests 36,
  SingleWindowTests 7 green (build/after-session-v3.log).
- Next: the QML (SheetBar component, list under it, pages, Main.qml keys),
  then the converter list, the Hyprland key, the grey contrast.
- Resume: `CALC_ONLY=SheetListTests bin/test`.

## 0.12.0, package 2: the window (sheets, lists, keys), grey text, scratch key

- `SheetBar.qml` (tabs, "+", "Add to list", "⋯" with copy/save/save all,
  plans, rename/close/reopen, the three popups) and `SheetTape.qml` (the
  list; date and finance entries on two lines) on the Simple, Scientific,
  Programmer, Date, Finance and Converter pages. Main.qml: the sheet keys in
  every mode but the converter, Ctrl+Enter/Enter/copy keep, the history
  sheet starts below the number, the scratch window's title and note.
- Found and fixed with tests: the "⋯" menu took the keyboard back from the
  rename/close popup (`SheetUiTests::menuPopupsKeepTheKeyboard` failed
  first); Enter on a unit list or date field must not keep (Main checks the
  key handler has the focus); the converter tab test's pointer rested under
  the opened list.
- G216: `Theme::readable`/`contrast`; the theme's grey is kept in
  `m_themeMuted`. Own theme: #7a7a7a → #828282, 4.53 on the menus.
- Hyprland: `SUPER + XF86Calculator` → `calc --new-window`, window rule for
  `calc-scratch`; backup and way back in RUECKWEG.md.
- Suite once: 3843 passed, 1 failed (a help test expecting Finance last;
  fixed), 6 skipped (build/full-v0120a.log).
- Next: `build/triple.sh v0120`, qmllint, privacy check, commit, package.
- Resume: `build/triple.sh v0120`.

## 0.12.0 done

- `build/triple.sh v0120`: three times 3844 passed, 0 failed, 6 skipped
  (28 classes at once in run c). qmllint: the same kinds of warnings as at
  bee9ba0, no new "not implemented". Commit 1f324aa; package
  `calc-omarchy-0.12.0-1` built from it (912,155 bytes, "calc 0.12.0").
- Not pushed, not installed. Next: the user installs and tries section 19
  of the try-out list; push of 0.11.2 to 0.12.0 only after the user's click.

## 0.12.1 done (release audit of 2026-12-01)

- Findings F-010, F-012 to F-015, F-019 to F-022 fixed test-first (G217 to
  G227); F-011 refuted (the entry menu already closes when the sheet changes).
- `build/triple.sh v0121`: three times 3857 passed, 0 failed, 6 skipped.
- Next: commit, package 0.12.1, `agy-review reaudit`; then the accepted
  features for 0.13.0 (open a saved sheet, dates in the notepad, formula
  templates, desktop search, fraction key and prime factors).
- Resume: `build/triple.sh v0121` to re-check, then commit.

## 0.13.0 FEAT-007 (fraction view and prime factors) done

- Branch `feat/fraction-primes` from c78e55e: "a/b" (`frac`, key F) and
  "primes" (`primes`, Shift+F) in Scientific's Function flyout, engine
  overlay for display/expression plus a `note` property; help row added.
- Tests first (red before, green after): 11 engine tests in
  `tests/test_calcengine.cpp`, one UI test plus the help check in
  `tests/test_ui.cpp`.
- `build/triple.sh feat007`: three times 3881 passed, 0 failed, 6 skipped
  (28 classes at once in run c). qmllint: no warnings in the two changed files.
- Next: merge into the 0.13.0 line; GATES.md G229/G230 are ticked there.
- Resume: `build/triple.sh feat007` to re-check.

## 0.13.0, package: open a saved sheet (FEAT-009) and formula templates (FEAT-010)

- "Open …" in the notepad's "⋯" menu and Ctrl+O (Standard only):
  `Notepad::openFile`, `src/notepadimport.*` (1 MiB, UTF-8, calc's
  Markdown table and "Save all" sections, text export stripped only where
  calc gets the same result again). Lines from a file are not sent to the
  AI until changed; kept per sheet and in the session ("fromFile").
- "Insert template …": `src/notepadtemplates.*`, ten templates, a filter
  popup in StandardPage.qml, inserted as one undo step.
- New tests (red first): OpenFileTests, OpenFileAiTests, TemplateTests,
  NotepadFilesUiTests (tests/test_openfile.cpp, tests/test_ui_notepadfiles.cpp).
- `build/triple.sh v0130ab`: three times 3897 passed, 0 failed, 6 skipped
  (32 classes at once in run c). qmllint: no new kinds of warnings.
- Next: review, merge into the 0.13.0 line. Resume: `build/triple.sh <tag>`.

## 0.13.0 FEAT-005 (dates in the notepad, G233) done on feat/notepad-dates

- New `src/notepaddates.{h,cpp}` reads date lines and calculates them with
  DateCalc; Notepad passes names of date lines as dates. Tests:
  `tests/test_notepaddates.cpp` (red before: 41 failed, 6 passed guards).
- Corpus: 12 lines appended, no existing row changed.
- `build/triple.sh feat005b`: three times 3904 passed, 0 failed, 6 skipped.
- Next: merge into 0.13.0 by the coordinator.
- Resume: `build/triple.sh <tag>` to re-check.

## 0.13.0 merged (all five features), whole-suite check pending

- main = 5f1ba18: FEAT-011 (eeb3690), FEAT-007 (merge 01684d1), FEAT-009/010
  (merge 1dcb0be), FEAT-005 (merge 5f1ba18); F-021 rest 9fd87f8.
- README/SPEC text for --eval/--quick is in the working tree, not committed.
- Next: read build/t3-v0130pre-summary.txt; if green, version 0.13.0, docs for
  the other features, triple run, package.
- Resume: `build/triple.sh v0130pre` (re-run if the summary is missing).

## 0.13.0 finished in the working tree (version, docs, internal review fixes)

- Whole suite on 5f1ba18 (`build/triple.sh v0130`): runs a and b 3974/0/6;
  run c one timeout in `closePopups()` under load (now 30 s).
- Version 0.13.0 in main.cpp, PKGBUILD, README, SPEC; help names dates in
  the notepad and `calc --eval`/`--quick` (G236).
- Internal review (13 agents) fixes I-01 to I-06, each test red first
  (checked on a copy with the fixes taken out).
- Next: `build/triple.sh v0130b` green, commit, `bin/package` outside the
  sandbox, then the external review.
- Resume: `build/triple.sh v0130b`.

## 0.13.0: CodeRabbit on 255083b..14c823a, three minor findings

- Whole suite on the clean commit 14c823a (`build/triple.sh v0130h`): three
  times 4004 passed, 0 failed, 6 skipped.
- Fixed, each test red first: a clock set back within the hour is a check
  due; a fraction pasted over an error ends the error; a fraction with up
  to 32 digits above the bar pastes back. Grouping in a pasted fraction
  stays refused (the copy has none; a lone comma is a decimal comma).
- `build/triple.sh v0130i`: three times 4007 passed, 0 failed, 6 skipped.
- Next: `bin/package` outside the sandbox, the user installs; push as a
  pull request after the user's go.
- Resume: `build/triple.sh <tag>` to re-check.

## 0.13.0: second look of the external review (calc-2026-12-03-reaudit)

- Two reviewers on 6afd3ce: no critical or high finding; F-001 to F-014
  fixed or partly fixed (F-008, F-009, F-011 rest: left, medium), three new
  medium findings fixed in f4ab0f1, each test red first: F-019 (a duration
  beside a date stays when a file is opened), F-020 (budget for trying
  answers when a file is opened: 5,000 question rows 5.6 s, before over
  5 min), F-021 (the converter's "Outdated" note follows midnight).
- CodeRabbit on 6afd3ce..f4ab0f1: one finding, declined (the tests run with
  a fixed day, tests/main.cpp).
- `build/triple.sh v0130j` on f4ab0f1: three times 4010 passed, 0 failed,
  6 skipped.
- Next: package, push as a pull request.
- Resume: `build/triple.sh <tag>` to re-check.

## 0.13.0: review comments on pull request 5 (cubic 27, CodeRabbit app 4)

- Every comment checked against the code at 5fc2bd0. Confirmed and fixed,
  each test red first: 24. Declined with a reason: 7.
- f0a39db notepad: settings saved under a lock file; a broken AI switch is
  written as off; opening a file takes a date column off only beside a line
  counting from today, a "rates" note counts only beside a rate line; a
  date in parentheses calculates; the new-day test checks the line above.
  Declined: more than 20 rounds when opening (a chain needs one round, test
  added), trailing spaces before the result column.
- 7e1a4e9 engines: grey text tries the other of black and white; older
  rates of another window are not taken; "margin" no longer finds the
  markup template; README on the rates of --eval; no save timer in a
  further window; binary sheet results padded; pasted fraction up to a
  denominator of 1,000,000; MR after a function keeps the history value.
- 3dc1fcc UI: accessible name of a sheet row says the base; tab titles are
  plain text; bridge scripts with Windows line ends; test setup resets the
  notepad; four help lines; the 0.11.1 script checks the keyboard.
  Declined (measured): row menu after Ctrl+PgDn, F10 over the result menu,
  pointer over the template menu, Programmer keys at 500 px (SPEC rule).
- Next: `build/triple.sh v0130l`, push to release/0.13.0, answer and
  resolve the threads, merge, package.
- Resume: `build/triple.sh <tag>` to re-check.

## 0.13.1 (04.12.2026): rest of review F-008, F-009, F-011; Programmer keys; margin template

- F-011: a template is inserted as a block of its own (after the block
  with the cursor, or in place of an empty line, with empty lines to the
  text beside it); no result of the sheet changes.
- F-009: only the lines in view (and 30 around them) have a result label
  (`Notepad::linesFrom`); line starts are counted once per change. A key
  in a sheet of 5,000 lines: about 30 s before, about 0.1 s after
  (offscreen, 3 keys each at the end and the top).
- F-008: reference slots come in blocks of 100,000, one more per further
  100,000 lines of a notepad; two notepads never share one.
- Programmer: one sheet row per 250 px of page height.
- New template "Margin in percent" (last in the list).
- Tests first, red on the old code: build/t3-v0131-red.log (7 red), and
  `UiTests::longSheetShowsTheResultsInView` red on fa0c507.
- `build/triple.sh v0131b`: 3 x 4,038 passed, 0 failed, 6 skipped.
- Next: commit, review stage (large change), PR, package 0.13.1.
- Resume: `build/triple.sh <tag>` to re-check.

## 0.14.0: weekdays and "in 3 Tagen" in the notepad (05.12.2026)

- Weekdays are dates: "nächster Freitag" / "next friday" (after today),
  "letzter Montag" / "last monday" (before today), "diesen Freitag",
  "this friday" and a full name alone between operators (today or the next
  one). Short names only after such a word. "übermorgen", "vorgestern".
- "in 3 Tagen", "in 3 days" = today + duration; "vor 3 Tagen", "3 days ago"
  = today − duration. "5 km in m" stays a conversion.
- `NotepadDates::countsFromToday` replaces the word list in
  `Notepad` for files opened on another day.
- Tests first, red on the old code: build/t-v0140-red.log (39 red).
- `build/triple.sh v0140a`: 3 x 4,084 passed, 0 failed, 6 skipped.
- Next: review stage (large change), PR, package 0.14.0; then the
  screen-reader gaps from the audit as 0.15.0.
- Resume: `build/triple.sh <tag>` to re-check.
- Review calc-2026-12-05-wip-2 (Antigravity + Codex): F-001 to F-005
  confirmed and fixed: phrases from today are one date (also right of a
  minus), parentheses count, a word after the duration makes a note,
  "in 14 Tagen" counts from today in a reopened file, a name spelled like
  a weekday stays a name. Tests first (11 red: build/t-v0140-review-red.log).
- `build/triple.sh v0140b`: 3 x 4,096 passed, 0 failed, 6 skipped.
- Re-audit calc-2026-12-05-reaudit: F-001 to F-005 fixed, gate passed. New
  F-006 (medium): a new regular expression per name and line on opening a
  file. Now only the words found are looked up in a set. Measured: 5,000
  named lines with results open in 3.0 s; on 8442353 the same open hit the
  test's 300 s limit.
- `build/triple.sh v0140c`: 3 x 4,096 passed, 0 failed, 6 skipped.
- CodeRabbit on c39ff57..385839b: 1 finding (a name of several words such
  as "Freitag Termin" was not taken out as a whole), confirmed, test first
  (red), fixed without an expression per name; 5,000 named lines open in
  2.5 s. `build/triple.sh v0140d`: 3 x 4,097 passed, 0 failed, 6 skipped.
- Next: PR for release/0.14.0, cubic, merge, package 0.14.0.

## 0.15.0 (version not bumped yet): screen readers (05.12.2026)

- Seven gaps of the screen-reader audit closed, on branch
  feat/screen-reader: results and errors announced (polite; after Enter in
  the calculators, settled in Finance, Date and the notepad's typed line);
  the key handler named (mode and number); F6 to the notepad's question
  answers (arrows/Tab move, Enter/Space answer, Esc back; Tab in the text
  still a tab); popups take the keyboard and are named (`PopupKeys`, menus
  through `MenuList`), keys go on where they went before, the keyboard
  comes back on close; error and question lines read with their text; the
  result menu on Menu and Shift+F10; toggles checkable/checked through
  `CalcKey.toggle`, day and unit `selected`.
- Tests first: `tests/test_ui_screenreader.cpp` (ScreenReaderUiTests, 10
  tests), red on c39ff57: build/t-a11y-red.log (10 of 10 failing; the
  class was still called A11yUiTests there, renamed because triple.sh's
  class pattern skips digits).
- `build/triple.sh a11y`: 3 x 4,096 passed, 0 failed, 6 skipped (run c:
  all 35 classes at once).
- Found on the way: Qt writes a button's own checked/checkable over any
  `Accessible.checked` when a reader starts listening; Qt takes no
  `Accessible.name` on a Popup, Drawer or Menu.
- Not tried with Orca (not installed); only Qt's events were measured.
- Next: version 0.15.0 (main.cpp, PKGBUILD, README), review stage, PR.
- Resume: `build/triple.sh a11y`.

## 0.15.0: version and README (05.12.2026)

- Branch feat/screen-reader rebased onto 56518ba (0.14.0 after reviews);
  version 0.15.0 in main.cpp, PKGBUILD, README, SPEC; README paragraph
  "Screen readers".
- `build/triple.sh v0150a` (re-run by the session itself, not only the
  builder): 3 x 4,109 passed, 0 failed, 6 skipped.
- Next: review stage (large change), PR after 0.14.0 is merged, package.

## 0.17.0 (version not bumped yet): faster, no new functions (25.12.2026)

- Branch perf/0.17.0. The notepad keeps a line's result and its reference
  slot when the line only moves, and while another sheet is shown
  (`Notepad::Calculated`, `releaseSlots`); libqalculate is waited for in
  short steps (`Qalc::Private::calculate`); its definitions load beside the
  start (`Qalc::loadAhead`), as do the certificates before the first https
  request (`src/tls.*`); a second start quits before it loads anything
  (`Session::runningInstance`); result labels stay between key presses.
- Measured with build/bench2 (old against new, same load): Enter at the top
  of 100 lines 153 -> 4 ms, another sheet and back 324 -> 3 ms, open 500
  lines 1,327 -> 749 ms.
- Tests: tests/test_reuse.cpp (new), test_sheets.cpp referencesNeverOverlap.
- Bug hunt: eight read-only reviewers on a frozen copy in build/audit; their
  findings are in the workflow journal. Next: fix each with a red test first.
- Resume: `build/partest.sh <tag>` (whole suite in several processes, about
  3.5 minutes, summary in build/par-<tag>-summary.txt).
- Second commit: QML as byte code in the program, unchanged rate files not
  written. `build/partest.sh perf2`: 4,236 passed, 0 failed, 6 skipped.
- Bug fixing (26.12.2026): six packages merged, each with a red test first
  (tests/test_fix_engine, _freetext, _services, _qalc, _ui, _notepad.cpp);
  version 0.17.0 in main.cpp, PKGBUILD, README, SPEC.
- Official build, whole suite three times on 9771ea2 (4 and 5 processes at a
  time, then every class at once): 4,926 passed, 0 failed, 6 skipped each.
- Start, 0.16.0 against 0.17.0: 344 -> 226 ms with an empty sheet.
- Three corpus lines changed with the user's consent (12 EUR/h * 40 h/week;
  450 km / 6 l/100km twice), d873a47.
- External review of d873a47: confirmed and fixed, each with a red test first:
  F-001 (exchange rates turned round or multiplied), F-002 (Programmer's line
  after a word size change), F-008 (a line taken back is not sent to the AI),
  F-005 (SPEC). Refuted: F-003, F-004, F-006, F-009, F-010, F-011. Known, not
  fixed: F-007 (saving the AI key waits for the keyring).
- Re-audit of 32ab1fc: all of these confirmed as fixed; two neighbours of
  F-001 found and fixed (F-012: 22 $/h / Kurs; F-013: Kurs ^ -1). 6,000
  random lines: none changed by that.
- `build/official.sh v0170d` on 502dfbf: 3 x 4,986 passed, 0 failed.
  CodeRabbit on the fixes: no findings. Pull request #10.
- cubic on #10: 18 comments, 12 taken (a client taken away while it waits
  sends nothing, the entry the keyboard is on stays in view, a selection
  colour of old themes, a sign in a Finance message, 2 ms of a time limit,
  five tests, SPEC), 6 answered with the reason.
- GitHub's run was red: NotepadFixTests left the real date behind for the
  classes after it in the same process (a58e7b4). build/official.sh runs each
  class on its own and cannot see that: run build/tests/calc_tests without
  CALC_ONLY once before a push.
- `build/official.sh v0170g` on d4ad679, the last commit with code: 3 x 4,988
  passed, 0 failed, 6 skipped.
- Next: merge #10, the package.
- Resume: `build/official.sh <tag>` (official build and the three runs).
