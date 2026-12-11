---
paths:
  - "firmware/**"
---

# Testing

- Each module with logic has a ztest application in `firmware/tests/<module>/` that builds for
  `native_sim/native/64`.
  With the nRF Connect extension, list it in your local `.vscode/settings.json` (git ignores `.vscode/`).
- Test pure functions directly. Put hardware-independent logic in a function that takes inputs and
  returns outputs, so that the test does not need the board.
- Test boundaries and edge cases: exactly at a threshold, one below, one above, the unknown or
  error input, and repeated inputs (no chatter).
- An assert message in a test says what was fed in and what was expected.
- Fakes in the tests are pure recorders: they count calls and return fixed values, and they hold no retry or skip logic.
- Before you push, the CI checks MUST pass locally (`/check`, these two commands, and the `ci/linux-docker.sh` tasks) where possible:

  ```bash
  west build -p always -b nrf52840dk/nrf52840 firmware
  ```

  ```bash
  west twister -T firmware/tests -p native_sim/native/64 --inline-logs
  ```

  `native_sim` does not run on Windows (twister filters it out), so on Windows the suites run on the DK, or on `native_sim` in Docker with `bash ci/linux-docker.sh twister`.
  The `dk-bench` skill has the commands.

- CI also runs every suite with ASan, LSan and UBSan (`ci/linux.sh sanitize`) on each pull request that changes the firmware.
  A sanitizer report fails the test.
- gcovr coverage (`ci/linux.sh coverage`) runs on a push to `main`, every Monday and on a manual run, not on pull requests.
  It has no threshold; it uploads a report.
- Code that parses bytes from outside the device or from flash has a libFuzzer target in `firmware/fuzz/<name>/`.
  The target checks the same properties that the unit tests check, and CI runs it for 60 s on a push to `main`, every Monday and on a manual run.
  Before you merge a change to a parser, run its target with `bash ci/linux-docker.sh fuzz <name>`, because pull requests do not fuzz.
  A new target is trusted only after it has found a bug planted in a copy of `firmware/`.

- A bug fix SHOULD come with a test that fails without the fix.
- A change to behaviour lands a characterization commit first.
  That commit pins today's behaviour and passes on unchanged `src/`.
  The fix commit then changes only the assertions that describe the agreed change.
- A new test is trusted only after it has failed once.
  Break the rule it guards in a copy of `firmware/`, never in the repo, and record which cases failed.
- Things that CI cannot test (power draw, the real watchdog, BLE with a phone) MUST be tested on
  the board for changes that affect them. Say in the PR what you tested on hardware and what you
  did not.
