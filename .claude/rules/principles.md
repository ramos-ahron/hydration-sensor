---
paths:
  - "firmware/**"
---

# Core principles

## Correctness before cleverness

- Code MUST do what its documentation says, on the real board and on `native_sim`.
- Prefer the plain implementation. Do not hide ordering, lifetime, or failure behind compact
  tricks.
- Do not add states, layers, Kconfig options, or caches without a real consumer.
- Make invalid states hard to represent: use enums instead of magic integers, and keep module
  state private.
- Check inputs at the boundary where they enter the system (shell commands, ADC readings, BLE
  writes, stored data).

## Failures are values, contract violations are bugs

There are two kinds of "wrong":

| Kind                                  | Example                                                                                | Mechanism                             |
| ------------------------------------- | -------------------------------------------------------------------------------------- | ------------------------------------- |
| Expected runtime failure              | ADC not ready, flash write fails, BLE link lost, bad shell argument                    | Return a negative errno and handle it |
| Contract violation (programmer error) | FSM entered a state from an illegal predecessor, index out of range from internal code | `__ASSERT()`                          |

- Do not use `__ASSERT()` to check input from hardware, users, or radio. Asserts are compiled out
  when `CONFIG_ASSERT=n`.
- Do not return an error code to paper over a programmer error.
- Never report success (`return 0`) when the work was not done.

## Make ownership, lifetime, and context visible

For every piece of state, a reader must be able to answer:

- **Owner:** which module (`.c` file) owns it?
- **Lifetime:** is it static for the whole run, or does it become invalid (for example a buffer
  that a callback borrows)?
- **Context:** which execution contexts touch it: ISR, a specific thread, the system work queue,
  a timer expiry function?
- **Protection:** what lock or atomic protects it, if more than one context touches it?

Function names and types SHOULD answer these without reading the implementation.
When they cannot, a test or an assert pins the answer, and a rule file states it (for example the
thread rules in `concurrency-and-memory.md`).

## Small interfaces, cohesive modules

- A module exposes functions, not variables. Keep state `static` in the `.c` file.
- Expose the smallest API that current callers need.
- Keep pure logic separate from hardware access, so you can test it on `native_sim`
  (`batt_classify()` in `safety/battery.c` is the model to follow).
- Lower-level modules (`ui/`, `safety/`, `common/`) SHOULD NOT depend on higher-level ones. The
  one allowed upward path is posting events to the FSM with `fsm_post()`.
- `common/enum_to_string` is the one exception: it includes the headers of the enums it names,
  so that every enum name lives in one table (`api-design.md`). It reads those enums and calls
  nothing in their modules.

## Optimize from evidence

- Correct first. Then measure (current draw, stack usage with the thread analyzer, timing) before
  you optimize.
- Battery life is the main performance budget. Prefer designs that let the CPU and peripherals
  sleep over designs that poll.
- Write down any non-obvious optimization and the measurement behind it.
- Before you propose an optimization (a thread, a queue, a cache, a config option), read
  `docs/OPERATIONS.md`. Record each measurement there with its setup, the proposal, the number
  after the change, and whether it was kept, removed or rejected.
