---
paths:
  - "firmware/**/*.{c,h}"
---

# Code style

## Formatting

### The formatter is the authority

- The root `.clang-format` defines C formatting. CI runs the clang-format that `uv.lock` holds,
  with `--Werror`, on every tracked `*.c`, `*.h`, `*.cpp` and `*.hpp` file. Run the same one locally
  through uv; any other clang-format on PATH (the NCS toolchain ships 17) can format differently:

  ```bash
  git ls-files '*.c' '*.h' | xargs uv run clang-format -i --style=file
  ```

- Every tool a check runs comes from `uv.lock`, and no document states its version.
  `pyproject.toml` gives a tool whose output a check compares
  (clang-format, ruff) a `==X.Y.*` range, so a new patch arrives as a Dependabot pull request
  that changes only `uv.lock`, and a new major version needs its own commit.

- Do not fight the formatter with manual alignment or `// clang-format off`.
  The off/on pair is a comment, and the code has no comments (`comments.md`).
  Change the code or `.clang-format` instead.
- To change a formatting rule, change `.clang-format` in its own commit and reformat in that same
  commit. Do not mix that with functional changes.

### What the formatter enforces (summary)

The configuration file wins if this summary is out of date.

- 4-space indent, no tabs, 100-column limit.
- Linux brace style: function braces on their own line; braces for `if`/`for`/`while`/`switch` on
  the same line.
- `InsertBraces: true`: every control-flow body has braces, even one statement.
- Short bodies MAY stay on one line when the formatter produces it, for example
  `if (mv < 0) { return prev; }`.
- `case` labels are indented inside `switch`.
- LF line endings and a final newline.
- Include groups and their order (see "Include order").

### Rules the formatter does not check

- Files MUST be UTF-8 with LF endings (`.gitattributes` sets `eol=lf`). Configure your editor so
  it does not write CRLF.
- No trailing whitespace, no more than one blank line in a row, no merge-conflict markers.
- One variable per declaration statement.
- Initialize a local where you declare it if the value is known. Zephyr style puts declarations at
  the top of the block, followed by one blank line; follow that in new code.
- Keep a formatting-only change out of a functional commit. Format only the lines you touch.

## Files and layout

### Directory structure

```text
firmware/
├── CMakeLists.txt        globs src/**/*.c
├── Kconfig               application options
├── prj.conf              default build
├── prj_bench.conf        bench hooks, added with -DEXTRA_CONF_FILE
├── size_budget.json      flash and RAM budget of the default image
├── boards/<board>.overlay
├── cmake/                warnings.cmake, and crash_report.cmake with build_id.ld for the app
├── src/
│   ├── main.c
│   ├── bioz/             bio-impedance math: calibrate, fit, quality, score
│   ├── ble/              GATT service and the packet wire format
│   ├── common/           enum names and the hs shell, no hardware access
│   ├── crash/            Crash report and Failure report: fault handler, log ring, report format
│   ├── fsm/              state machine, one file pair per state
│   ├── hs/               project constants (thresholds.h)
│   ├── pipeline/         the measurement pipeline and its work queue
│   ├── safety/           watchdog, battery, VBUS lockout
│   ├── sensors/          AFE, accelerometer and temperature
│   ├── storage/          the Log of Records in flash
│   ├── uplink/           the Uplink: delivers unsent Records over BLE
│   └── ui/               LED, button
├── tests/<module>/       one ztest application per module
├── fuzz/<name>/          one libFuzzer application per parser (packet, log, report)
└── tools/                host tools: ble_decode.py, crash_decode.py, comment_ratchet.py, kconfig_refs.py, size_budget.py
```

The Linux runner and the host scripts are in `ci/` at the repo root: `linux.sh`, `linux-docker.sh`, `flash.sh`, `verify.sh`, `Dockerfile` and `codechecker_review.yaml`.
The Linux tools (west, gcovr, clang-tidy, CodeChecker) are the `linux` dependency group in `uv.lock`; `linux.sh setup` and `build.yml` export it into the NCS virtual environment with pip, next to the SDK's own requirements files.
`flash.sh` and `verify.sh` only start the Python in `ci/tools/` (`dk.py`, `flash.py`, `verify.py`), whose tests are in `ci/tests/`.

- A script MUST be a bash `.sh` file that runs in Git Bash, on Linux and on macOS. A `.ps1` MUST NOT be added.
  `comment_ratchet.py` fails in CI when git tracks a `.ps1`, and the `after_edit.py` hook blocks one as soon as it is written.
- A script SHOULD stay a thin entry point. Logic that bash does portably only with extra tools (JSON, serial ports, ELF files) goes into Python behind it.

- Each module is one directory under `src/`. A `.c` file and its public `.h` file have the same
  base name and live in the same directory.
- Put a new subsystem in a new directory. Do not add generic `utils.c` or `helpers.c` files.
- `CMakeLists.txt` globs `src/*.c`, so a new `.c` file is in the build when it is in `src/`. Run
  CMake again after you add a file.

### Header files

Every header MUST follow this template:

```c
#ifndef LED_H
#define LED_H

#include <stdint.h>

/* declarations */

#endif
```

- The include guard is `<FILE>_H` in upper case.
  (Do not add `#pragma once`. The project uses guards.)
- A header MUST compile on its own: include what it uses, and do not depend on the include order
  of the `.c` file.
- A header declares only the public API. Put private types, `static` functions, and
  implementation-only includes in the `.c` file.
- Do not define variables or non-`static inline` functions in a header.
- Forward-declare a struct (`struct k_work;`) when a pointer is enough and the full include is
  heavy.

### Include order

Every `.c` and `.h` file puts its includes in these groups, in this order, with one blank line
between groups:

1. Project headers: `"module/file.h"`, sorted.
   The paired header (`"safety/safety.h"` in `safety/safety.c`) is part of this group.
2. C library headers: `<stdint.h>`, `<errno.h>`, `<string.h>` and similar.
3. Zephyr and NCS headers: `<zephyr/...>`, `<nrfx...>`, `<hal/...>`.
4. Conditional includes, inside their `#if`.
   Shell includes are the exception: they go at the top of the one `#ifdef CONFIG_SHELL` block
   that holds the shell code (see `kconfig-and-devicetree.md`).

```c
#include "fsm/state_machine.h"
#include "safety/safety.h"

#include <errno.h>

#include <zephyr/kernel.h>

#if defined(CONFIG_HAS_NRFX)
#include <hal/nrf_power.h>
#endif

/* ... module code ... */

#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>

/* ... shell commands ... */
#endif
```

- `.clang-format` enforces groups 1 to 3 with `IncludeBlocks: Regroup` and `IncludeCategories`.
  clang-format sorts each group and does not move an include across an `#if`.
- `IncludeIsMainRegex` never matches, so clang-format does not move the paired header to a
  group of its own.
  A header must still compile on its own (see "Header files").

- Project includes MUST use the path from `src/`: `#include "fsm/state_machine.h"`. Do not use
  `../` paths.
- Include what you use. Do not rely on a header that something else includes for you.

### Order of contents in a `.c` file

Every `.c` file in `src/` and every `tests/*/src/main.c` puts its contents in this order, after
the includes (see "Include order"):

1. `#define` constants and macros.
2. Type definitions: `struct`, `enum`, `union`, `typedef`.
3. File-scope state.
   `LOG_MODULE_REGISTER()` or `LOG_MODULE_DECLARE()` comes first.
   After it, in the order that the dependencies need:
   - `BUILD_ASSERT()`.
   - `static` variables and `static const` tables.
   - Statically defined objects: `K_*_DEFINE`, `BT_GATT_SERVICE_DEFINE`, a `ZTEST_SUITE()` that
     names no function, and similar.
4. `static` function prototypes, only when an item above or below needs one.
5. `static` function definitions.
6. Public function definitions, in the same order as their declarations in the paired header.

```c
#include "ui/led.h"

#include <zephyr/kernel.h>

#define LED_FLASH_MS 100

struct led_slot {
    /* ... */
};

static struct led_slot slots[LED_PRIO_COUNT];
static void led_work_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(led_work, led_work_fn);

static void led_work_fn(struct k_work *work)
{
    /* ... */
}

void led_request(/* ... */)
{
    /* ... */
}
```

- A dependency wins over the order.
  An item that names something MUST come after it.
  If a static object or table names a `static` function, either put a prototype of the function
  directly above the object and keep the object in group 3, or put the object directly after
  the function definition.
  Examples are `SYS_INIT()`, `K_WORK_DEFINE()`, `BT_CONN_CB_DEFINE()`,
  `SETTINGS_STATIC_HANDLER_DEFINE()`, `INPUT_CALLBACK_DEFINE()`, a callback table such as
  `auth_cb`, and a `ZTEST_SUITE()` that names `setup` or `before`.
- A `static` function comes before every public function.
  A file with no paired header (for example `main.c`, `button.c`, `hs_shell.c`) keeps its public
  functions and `ZTEST()` cases in their existing order.
- An `#if`/`#ifdef` guard moves with the item that it describes.
- A top-level `#if ... #endif` block moves as one unit.
  Do not split it or merge it with another block.
  Put it at the position of its first item, for example a block with a `static` function and
  its `SYS_INIT()` goes with the static functions.
- The `#ifdef CONFIG_SHELL` block stays last in the file (see `kconfig-and-devicetree.md`).
- Keep a paired header and its `.c` file in the same order.
  A public function SHOULD NOT be defined without a declaration in the paired header.
  If a test or shell hook needs one, declare it in the header and guard it as `api-design.md`
  says.
- clang-format does not check this order.
  To change only the order, move whole blocks and change no token.
  Put the move in its own commit, apart from functional changes (see "Rules the formatter does
  not check").
  Check it with a tool, not by eye: the file before and after the move MUST have the same code
  tokens.
  Compare the sorted non-blank lines, for example `git show HEAD:<file>` against the working
  copy.
  A difference only in the alignment that clang-format adds is allowed.

## Naming

All identifiers are `snake_case` except macros, Kconfig symbols, and enum constants, which are
`UPPER_SNAKE_CASE`. No Hungarian or type prefixes.

| Symbol                | Convention                                  | Example                                        |
| --------------------- | ------------------------------------------- | ---------------------------------------------- |
| Public function       | `<module>_<verb/noun>`                      | `safety_init()`, `led_request()`, `fsm_post()` |
| File-local function   | `static`, short descriptive name            | `batt_read_hw()`, `reset_cause_read()`         |
| File-local variable   | `static`, descriptive                       | `batt_lvl`, `wdt_id`                           |
| Enum type             | `<module>_<name>_e`                         | `led_pattern_e`, `state_event_e`               |
| Enum constant         | `<MODULE>_<NAME>_<VALUE>`                   | `LED_PAT_BEAT`, `STATE_EVENT_BATTERY_CHANGED`  |
| Count sentinel        | `<PREFIX>_COUNT`, last                      | `LED_PRIO_COUNT`, `FSM_TIMER_COUNT`            |
| Struct                | `struct <module>_<name>` (no typedef)       | `struct led_slot`                              |
| Macro / constant      | `<MODULE>_<NAME>`                           | `BATT_CRITICAL_MV`, `LED_FLASH_MS`             |
| Shell command handler | `cmd_<name>`                                | `cmd_batt()`                                   |
| Work / timer handler  | `<name>_fn` or `<name>_handler`             | `batt_work_fn()`                               |
| Kconfig symbol        | `<NAME>`, no project prefix                 | `CONFIG_BENCH_ALLOW_USB`                       |
| Test                  | `test_<behaviour>` in `ZTEST(<suite>, ...)` | `test_no_chatter_low`                          |

### Rules

- Every public symbol in a header MUST start with the module prefix. This is C: there are no
  namespaces, so the prefix prevents collisions with Zephyr and the SDK.
- Kconfig symbols do not need a project prefix.
  A new name MUST NOT collide with an upstream Zephyr or NCS symbol: search for it in menuconfig
  or in the SDK before you add it.
  A reference to an undefined `CONFIG_` symbol does not cause a build error: `IS_ENABLED()`
  silently returns 0. Check that each `CONFIG_` name you use exists in `Kconfig`.
- **Units go in the name** for any physical quantity in a primitive type: `_mv`, `_ma`, `_ms`,
  `_us`, `_s`, `_hz`, `_pct`. Example: `period_ms`, `BATT_MARGIN_MV`. Do not mix units without an
  explicit conversion (`CONFIG_MEASURE_INTERVAL_S * MSEC_PER_SEC`).
- Booleans and predicate functions read as a true statement: `inited`, `wdt_ok`,
  `safety_vbus_present()`. Do not use inverted names such as `not_ready`.
- Name functions by what they do, including side effects: a function that can block has a name
  that says so (`*_wait`), and a function named like a query MUST NOT change state.
- Use full words for public APIs. Accepted abbreviations: `batt`, `lvl`, `ms`/`mv`/units, `wdt`,
  `fsm`, `ble`, `adc`, `gpio`, `isr`, `err`, `ev`, `cfg`, `prio`, `pat`. Add to this list in this
  file rather than inventing a new one in one source file.

## Control flow and expressions

- Use early returns for invalid input and unmet preconditions.
- `switch` on an enum lists every value and has no `default:` when the set is closed, so the
  compiler warns when you add a value. Use `default:` only when unknown values are expected, and
  handle them.
- Intentional fallthrough MUST use `__fallthrough;` (Zephyr's attribute macro). Labels that share
  a body do not need it.
- No assignment inside an `if` or `while` condition.
- Parenthesize mixed `&&` and `||`. If a condition is hard to read, give part of it a name with a
  `const bool`.
- No nested ternary operators. A single ternary that selects between two simple values is fine.
- No comma operator outside a `for` header.
- Do not change the same variable twice in one expression, and do not depend on argument
  evaluation order.
- Every loop that can wait on hardware MUST have a timeout or a bound.
