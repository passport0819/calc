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
