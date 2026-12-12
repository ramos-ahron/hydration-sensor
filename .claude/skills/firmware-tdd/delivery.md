# The test list

Deliver the test list in this format, then stop.
Use `file:line` for every test you name.

```markdown
## Test list: <issue or change>

Criteria:

1. <criterion>
2. <criterion>

### Existing tests

| Criterion | Test                                            | What it asserts | Enough?                  |
| --------- | ----------------------------------------------- | --------------- | ------------------------ |
| 1         | `tests/<suite>/src/main.c:<line>` `test_<name>` | <assertion>     | yes / partly: <gap> / no |

### Layers

| Layer   | Runs                    | Catches            | Misses                |
| ------- | ----------------------- | ------------------ | --------------------- |
| <layer> | <which tests or checks> | <what it can find> | <what it cannot find> |

### New tests

| #   | Criterion | Extend or new | Test          | Closest existing test             | Why not extend it                    | Layer | Fails today because |
| --- | --------- | ------------- | ------------- | --------------------------------- | ------------------------------------ | ----- | ------------------- |
| 1   | 2         | extend        | `test_<name>` | (itself)                          |                                      | ztest | <reason>            |
| 2   | 3         | new           | `test_<name>` | `test_<closest>` at `<file:line>` | <why its setup or name does not fit> | ztest | <reason>            |

### Left out

- <criterion or case>: <why no test, and what covers it instead, or the risk accepted>

### Questions

- <a decision the orchestrator must make before tests are written>
```

## The layers in this repo

| Layer                                        | Catches                                                                                                                   | Misses                                                                             |
| -------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------- |
| ztest on `native_sim` (CI, `ci/linux-docker.sh`) | Logic in pure functions and modules with fakes; runs on every push; ASan, LSan and UBSan in the `sanitize` task          | Real hardware, timing, the real watchdog, flash wear, BLE; on Windows only in Docker |
| libFuzzer (`firmware/fuzz/`, `ci/linux-docker.sh`) | Memory errors and broken invariants in parsers over millions of inputs                                                    | Code that no target calls; anything beyond its 60 s run                            |
| ztest on the DK (`dk-bench`)                 | The same suites on the real nRF52840: real flash, real watchdog, real timing                                              | Modules that no suite builds (for example `ble_service.c`), power draw             |
| Build-configuration checks (CI `build.yml`)  | A bench or test hook in the default image, a missing Kconfig symbol, a build that breaks with the shell or enum names off | Behaviour at run time                                                              |
| Shell on the board (`hs` commands)           | End-to-end behaviour of the default or bench build: states, Records, lockouts                                             | Anything the shell cannot trigger, such as a failed watchdog init; it is manual    |
| Laptop as BLE central (`ble_decode.py`)      | Records really reaching the laptop and decoding                                                                           | Link edge cases that are hard to provoke; it is manual                             |
| Host harness (scratchpad, never in the repo) | Claims over many inputs, such as old and new code giving the same bytes                                                   | Anything outside the compiled function; it is thrown away after the change         |

A criterion with no test must appear under **Left out** with its reason.
