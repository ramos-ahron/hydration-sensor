---
name: hs-verify
description: Use before reporting or acting on a measurable claim in this repo - a fix works, a change is faster or smaller, a stack fits, nothing changed - or when the user says verify this, prove it, or did this fix it. Compares a baseline with the change on the same setup and returns VERIFIED, NOT VERIFIED or INCONCLUSIVE; a performance number also gets a docs/OPERATIONS.md entry.
---

# Verify a claim

Verification proves or disproves one claim with evidence that someone can repeat.
A recap of what you did is not verification.

## Steps

1. Restate the claim so it can fail: condition, metric with its unit, threshold.
   "Faster" is not a claim; "`record_put` median under 15 ms on the DK, default build" is.
2. For a performance claim, read `docs/OPERATIONS.md` first: the question may already have a number.
   Write down which result would change the decision, and how much the number varies between runs.
3. Pick the smallest setup that can disprove the claim: a ztest case, a host script, the `hs` shell on the DK, a build output.
4. Take the baseline on the old state (the merge base or the parent commit) and the treatment on the change, with the same command, board, build, flash state and radio state.
5. Compare the raw output: numbers, logs, test output, image hashes.
6. Give exactly one verdict:
   - `VERIFIED`: the change moves the metric the predicted way, past the threshold, with no confound.
   - `NOT VERIFIED`: no change, the wrong direction, or short of the threshold.
   - `INCONCLUSIVE`: no valid baseline, too much noise, a failed run, or setups that differ.

## Questions for a performance number

- **What limits it?** Name the code path or resource that bounds the number, from timestamps or counters taken during the run, not from reading code.
- **Was each side set up the same way?** Default or bench build (`prj_bench.conf`), log level, flash state, a bond or no bond.
- **Is it physically possible?** Check it against flash erase and write times, the BLE connection interval and the UART baud rate. A result past a limit measured something else.
- **Did anything fail?** Count error return codes and dropped log lines. A failing call is often fast.
- **Did the work happen?** Show that the Record was written (`hs store stat`), the packet arrived (`ble_decode.py`), or the code ran.
- **Does it repeat?** At least 5 runs each where a run is cheap, alternating baseline and treatment. Report the median and the range. A difference smaller than the range is no difference.
- **Does it matter?** Give the share of the whole path that the user waits for.

Put timing code in a scratch copy of `firmware/`, never in the repo.

## Size and "no change" claims

- FLASH and RAM come from the build output, checked against `firmware/size_budget.json`.
- "No behaviour change" is proven by equal `zephyr.bin` SHA-256 hashes; otherwise `nm -S` shows the symbols that changed size, and the report explains each one.

## Report

```text
VERIFIED | NOT VERIFIED | INCONCLUSIVE
Claim: <the claim, as it can fail>
Evidence: <metric>: baseline=<...>, treatment=<...>, runs=<n>, range=<...>, limit=<...>
Setup: <board, build, flash state, radio state>
Why: <one short paragraph on the evidence and any confound>
```

Do not soften a negative result.
For a performance number, add or update the entry in `docs/OPERATIONS.md` with its template, and put the scripts and raw data under `docs/assets/operations/`.
