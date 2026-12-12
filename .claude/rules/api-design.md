---
paths:
  - "firmware/src/**/*.{c,h}"
  - "firmware/tests/**/*.c"
---

# Types, interfaces, errors and assertions

## Types and interfaces

- Use `<stdint.h>` fixed-width types for registers, protocols, stored data, and anything with a
  defined size. Use `int` for errno-style returns and small loop counters. Use `size_t` for sizes
  and counts of memory.
- Use `bool` from `<stdbool.h>`, not `int`, for true/false.
- Use an enum for every closed set of values. Give the enum a `_COUNT` sentinel when code
  indexes arrays with it, and size those arrays with it.
- Every enum MUST be a typedef of an anonymous enum, named `<module>_<name>_e`:
  `typedef enum { ... } led_pattern_e;`.
  Do not declare a tagged `enum <name> { ... };`.
- Enum names for logs and the shell come from `common/enum_to_string` (`<name>_to_string()`), a
  `switch` with no `default:`, so the compiler reports a value without a name.
  Do not add a parallel `const char *names[]` array indexed by the enum.
- Use a sentinel value (for example `BATT_UNKNOWN = -1`) only when it cannot be a valid value.
  Give it a name, and compare with the name, not with the number.
- Mark pointer parameters `const` when the function does not write through them. Mark lookup
  tables `static const`.
- Do not expose module variables with `extern`. If one is unavoidable (for example
  `fsm_msgq`, which the main loop in `main.c` reads), `concurrency-and-memory.md` says who
  may write to it and from which context.
- Test and bench hooks (for example `safety_set_batt_override()`) MUST be guarded by Kconfig as
  `kconfig-and-devicetree.md` says, and the `nm` check in `.github/workflows/build.yml` MUST
  list each one.

## Return values

- A function that can fail MUST return `int`: `0` on success, a negative errno (`-EINVAL`,
  `-EIO`, `-ENODEV`, `-EBUSY`, `-EPERM`, ...) on failure. This matches Zephyr.
- Use the errno whose standard meaning fits the failure, so the code shows what a return value
  means.
  When a caller depends on what a return value leaves behind (for example `-ENOMEM` from
  `safety_drive_begin()` when no watchdog channel is free), a test at the module's seam pins it
  (`test_drive_without_free_channel` in `tests/pipeline`).
- Check every return value that matters. When you ignore one on purpose, cast it to `(void)`:

  ```c
  (void)k_work_schedule(&batt_work, K_MSEC(BATTERY_PERIOD_MS));
  ```

  When the reason is not obvious, write it in the commit message.

- Do not continue after a required step fails, unless the fallback is deliberate and the commit
  that adds it says why. Example: when the battery ADC is missing, `safety_init()` logs a warning
  and keeps the level at OK.
- Output parameters are pointers, named for what they receive, with the unit in the name when
  the value has one (`rms_m_s2`). Write to them only on success.

## Assertions

- Use `__ASSERT(cond, "msg with %d context", value)` for invariants and preconditions that only
  internal code can violate, such as legal FSM predecessors.
- An assert condition MUST NOT have side effects. Asserts are compiled out when assertions are
  disabled.
- If a bad value can cause memory corruption even in a release build, add a runtime check as
  well as the assert.

## Initialization

- Init functions MUST be safe to call twice (return the stored result of the first call), or
  MUST assert that they run once.
- After an init failure the module MUST be in a defined state, and every public function MUST
  behave predictably in that state (for example do nothing, or return `-ENODEV`).

## Logging

- Each module registers or declares a log module (`LOG_MODULE_REGISTER(safety, ...)` or
  `LOG_MODULE_DECLARE(fsm, ...)`).
- Log at the point that has the context, once. Do not log the same failure at every level of the
  call stack.
- Include the useful values: `LOG_WRN("task watchdog init failed (err %d)", err)`, not
  `LOG_WRN("failed")`.
- `LOG_ERR`: an operation failed. `LOG_WRN`: degraded, but continuing. `LOG_INF`: state changes
  that a person needs to see. `LOG_DBG`: detail for development.
- Do not log in a hot path or in an ISR at `INF` or higher. Do not log at every periodic tick when
  nothing changed.
