---
paths:
  - "firmware/**/*.{c,h}"
  - "firmware/**/Kconfig*"
  - "firmware/**/*.conf"
  - "firmware/**/*.overlay"
  - "firmware/**/CMakeLists.txt"
---

# Preprocessor, Kconfig, and devicetree

- Prefer `IS_ENABLED(CONFIG_X)` in normal `if` statements over `#ifdef`, so both branches compile
  in every build. Use `#if` when the code cannot compile without the option (for example a
  missing header or a devicetree node).
- Shell code cannot compile without the shell.
  Put all of it (the shell includes, `cmd_*` handlers, `SHELL_CMD*`, `SHELL_*SUBCMD*` macros and
  shell-only tables) in one `#ifdef CONFIG_SHELL` block at the end of the file, with the
  includes at the top of the block, and close it with `#endif`.
  The firmware MUST build with `-DCONFIG_SHELL=n`.
- Use devicetree macros (`DT_ALIAS`, `GPIO_DT_SPEC_GET`, `ADC_DT_SPEC_GET`) for hardware. Do not
  hard-code pin numbers or peripheral addresses. Handle a missing node in a way that still
  builds on `native_sim`.
- Put tunable numbers (thresholds, timeouts, periods) in `hs/thresholds.h` or in Kconfig, with
  units in the name. No magic numbers in logic.
- A Kconfig option that a user may change needs a `help` text that says what it does and its
  unit.
- Macros: `UPPER_SNAKE_CASE`, every argument and the whole body in parentheses, no side-effect
  arguments. Prefer a `static inline` function when a macro is not needed.
- No `#if 0` blocks and no commented-out code. Git keeps the history.
- Bench hooks need `CONFIG_BENCH_HOOKS` and test hooks need an option from
  `firmware/tests/Kconfig.faults`, so neither is in the device image.
  Bench hooks: the setters behind `hs batt <mv>`, `hs vbus 0|1` and `hs store fault`, and
  `crash_bench_trigger()` behind `hs crash test`.
  A bench option that turns a safety lockout off and adds no symbol (`CONFIG_BENCH_ALLOW_USB`)
  `depends on BENCH_HOOKS`, because the `nm` check cannot see it.
  Test hooks: `CONFIG_RECORD_TEST_READ_FAULT`, `CONFIG_RECORD_TEST_META_WRITE_FAULT`,
  `CONFIG_RECORD_TEST_MARK_FAULT`,
  `CONFIG_SENSOR_TEST_OVERRIDE`, `CONFIG_CRASH_TEST_WRITE_FAULT`,
  `CONFIG_CRASH_TEST_CORRUPT_BLOCK`.
  Build the bench image with `-DEXTRA_CONF_FILE=prj_bench.conf`, never with
  `-DFILE_SUFFIX=bench`.
