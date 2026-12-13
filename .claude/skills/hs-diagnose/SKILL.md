---
name: hs-diagnose
description: Use when the firmware, a test, the DK or a host tool in this repo fails, crashes, resets or got slower, or the user says diagnose or debug this. Builds a feedback loop that goes red on the bug (ztest, native_sim, the DK shell, the BLE decoder), reproduces and shrinks it, tests ranked hypotheses, and fixes the root cause with a regression test.
---

# Diagnose a bug

Do the phases in order. Skip one only with a stated reason.

## 1. Build a feedback loop

This is most of the work. A loop that goes red on this bug finds the cause; without one, reading code only produces theories.
Try these, roughly in order:

1. A ztest case in the module's suite in `firmware/tests/<module>/`, run on `native_sim` (`bash ci/linux-docker.sh twister`) or on the DK (`dk-bench`).
2. A host tool's `--selftest` or `uv run pytest` for `firmware/tools/` and `ci/tools/`.
3. The `hs` shell on the DK over the serial port (`dk-bench`, "Drive the shell"), with the bench overrides `hs batt`, `hs vbus` and `hs store fault`.
4. The boot log with the state transitions, captured during a reset, and `hs crash show` for the Crash report and the Failure report.
5. The laptop as the BLE central: `uv run ble_decode.py`, or `ble_decode.py --hex` on a Record from `hs store list`.
6. A fuzz target for a parser: `bash ci/linux-docker.sh fuzz <packet|log|report>`.
7. `git bisect run` with a script, when the bug appeared between two known commits.
8. A comparison of two images: `zephyr.bin` SHA-256, then `nm -S` for the symbols that changed size.

The loop is ready when you have run one command that:

- drives the real code path and checks the user's exact symptom
- gives the same verdict each run (for a race: a high, pinned repro rate)
- runs in seconds, or in the shortest time the DK allows
- runs without a person; a step only a person can do goes into a bash script that prompts them

No such command, no phase 2. If you cannot build one, say what you tried and ask the user for access, a captured log or a Crash report.

## 2. Reproduce and shrink

Confirm the loop shows the failure the user described, not a nearby one.
Then remove inputs, steps and config one at a time, and keep only what the failure needs.

## 3. Hypotheses

Write 3 to 5 ranked hypotheses, each with its prediction: "if X is the cause, changing Y makes the bug go away".
Show the list to the user before you test it, then go on with your ranking if they don't answer.

If two fixes that share one premise have failed, write the premise down and test it before the next fix.

## 4. Instrument

Each probe tests one prediction. Change one thing at a time.
Put temporary logs or timing code in a scratch copy of `firmware/`, never in the repo, and tag each line with a unique prefix such as `[DEBUG-a4f2]`.

## 5. Fix with a regression test

- Fix the root cause, in the shared function every caller goes through (`ponytail`).
- Write the regression test first, with `firmware-tdd`, at a seam where the real failure happens. See it fail, then pass.
  If no seam can show the bug, say so: that is a finding about the design.
- Run the phase 1 loop again on the original, unshrunk case.

## 6. Clean up and report

- The original repro passes, the regression test passes, and no `[DEBUG-` tag is left (`git grep`).
- The commit message states the cause that turned out true, so the next person learns it.
- Report what ran on the DK, what ran on the host or in Docker, and what did not run.
