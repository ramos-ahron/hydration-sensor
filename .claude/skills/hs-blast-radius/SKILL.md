---
name: hs-blast-radius
description: Use on a Hard or Critical change in this repo, on a plan before it is built, or when the user asks what this could break, the blast radius of a change, or to check a small diff they don't trust. Finds what the change breaks outside the diff and proves the one fact it is safe because of by running code.
---

# Blast radius

Find what a change breaks somewhere else, before it ships.
Listing callers is not the job: `git grep` does that in a second.
The job is the breakage that grep does not show.

## Where grep stops in this repo

- The BLE packet: `PACKET_FIELDS` in `firmware/src/ble/packet.h` and its reader `firmware/tools/ble_decode.py`.
- Records already in the Log in flash on devices in use, written by older firmware.
- The Crash report and Failure report formats, and the tools that read them.
- Bonds stored in the settings partition.
- Thread and ISR context: which thread runs the changed code, which locks it takes, whether it can block, and the watchdog feed.
- Kconfig defaults, `prj.conf` and `prj_bench.conf`, and the `nm` check that keeps bench hooks out of the device image.
- `firmware/size_budget.json`, the CI workflows, `ci/` scripts and `.claude/`, which the whole team runs.

## How sure is each fact

For each fact the change's safety depends on, take it as far down this list as is cheap, and say where it stopped:

1. You said so. Worth nothing alone.
2. You pointed at a `file:line`, in this repo or in the pinned SDK checkout (its path is in `CLAUDE.local.md`).
3. You walked the failure step by step and showed it cannot happen.
4. You ran it: a test or script that calls the real code and fails if you are wrong.
5. You reproduced it on the DK.

## Steps

1. Read the change: the diff, the commits, the symbols it adds, changes and removes, and what it now does that the diff does not spell out.
2. Find the one fact it is safe because of. Most risky-looking changes are safe because of one fact, such as "this only runs on the main thread". Spend the time here.
3. Look where grep stops: the list above, the SDK source at the pinned version, the bytes another program reads.
4. For each risk, give how likely it is and what it costs. Keep the confirmed risks apart from the ones you checked and cleared. Cite a real `file:line`; never invent a caller.
5. Prove the one fact: write a ztest case, a script or a DK run that exercises the real code, run it, and paste the output.

## Report

- **What it does**, including the part that isn't obvious.
- **The one fact it is safe because of**, the step it reached, and the proof; or "unproven".
- **Risks**: how each breaks, `file:line`, likelihood, cost, and how to check.
- **Cleared**: what you checked and why it is fine.
- **Before merge**: the cheapest test that would catch the real bug.
