---
name: hs-sdlc
description: Start here for any task in this repo that edits files. Aligns with the user first, tiers the work (Light, Medium, Hard, Critical) by this device's risks, and names the repo skills, agents and commands for each phase. Also decides when two skills or rules disagree.
---

# AI SDLC for the hydration sensor

Align, then tier, then work the phases for that tier.
Each tier includes everything in the tiers below it.
This skill and the rule files in `.claude/rules/` win over any personal or plugin skill.

## 1. Align before any edit

Every task starts with alignment, at the depth its tier needs.
Tier first (section 2), then:

- **Light:** restate the goal in one sentence and list your assumptions.
  If two readings of the request lead to different work, ask one question; otherwise say which reading you took.
  Write the plan as steps, each with the check that proves it: `1. <step> -> check: <command or observation>`.
- **Medium:** run `hs-grill`, then build in the same context.
- **Hard:** run `hs-grill`, then `hs-spec`, then the `firmware-tdd` test list.
- **Critical:** as Hard, and the user approves each phase before it starts.

Look up facts yourself (files, `git log`, the SDK, `.claude/rules/live-docs.md`).
Put only decisions to the user.

## 2. Tier the work

Take the highest tier that any row hits.
State the tier and the row that set it before you start.

| Question | Light | Medium | Hard | Critical |
|---|---|---|---|---|
| Does one `git revert` undo it? | Yes | Yes | Needs a reflash with erase, a new bond, or a migration of stored data | No: Records on a device or a laptop are lost or misread |
| Who can observe it? | Nobody outside the module | Other modules, the shell, the log output | Anyone outside this repo, the BLE packet (`PACKET_FIELDS`, `ble_decode.py`), the Log layout in flash, the Crash report or Failure report format, CI, `ci/` scripts, `.claude/`, `AGENTS.md` | Data already on a device or a laptop, which the change could lose or misread |
| Device safety? | No | No | Touches the watchdog, the battery or VBUS lockout, a thread rule, an ISR or a flash write | Changes how one of them fails |
| Is the requirement clear? | One sentence | After one `hs-grill` | Needs a spec | Needs more than one session |
| Size | Up to about 100 changed lines | About 100 to 300, one logical change | Several PRs | Many PRs over phases |

A one-line change can be Hard: a Kconfig default, a log string a tool parses, a field order.

## 3. Phases

| Phase | Light | Medium | Hard | Critical |
|---|---|---|---|---|
| Design | - | `ponytail` | `hs-blast-radius` on the plan | Two shapes compared in `hs-grill` |
| Build | One commit (`commits-and-review.md`), with a test when behaviour changes | `firmware-tdd` when behaviour changes | `firmware-tdd` per issue; characterization commit first | One phase at a time |
| Verify | `/check` | `/check`, the app build, twister (`dk-bench`) | `bash ci/verify.sh` on the DK, or the `hardware-verifier` agent | Every affected safety path run on the DK |
| Review | `/review-change` | `/review-change` | `hs-blast-radius` proves the one fact the change is safe because of | A second person signs off |

Always on:

- A bug, a crash or a failing test: `hs-diagnose`.
- A claim about a number (time, size, current, stack): `hs-verify`, which also writes the `docs/OPERATIONS.md` entry.
- A mistake the user corrects for the second time: `hs-correct`.
- A comment in code: `delete-comment`. An issue or PR: `github-issues`.

## 4. Rulings

- When sources disagree, the order in `AGENTS.md` wins: device safety, tool configuration, rule files, nearby code.
- Ask or proceed: reversible code changes proceed, and you show the result.
  Ask first for product decisions, the packet or Log layout, data, a flash erase, a force-push, any GitHub or Jira write, and any change to `.claude/`, `AGENTS.md`, `CLAUDE.md` or an agent settings file.
- Tests: every behaviour change ships with a test at a seam agreed with the user. "No test" is argued in the PR.
- Deleting code: say why it exists first (`git log -S`, `git blame`). If you cannot, do not delete it; flag it.
- Refactors go in their own commit, never inside a feature commit.
- The author never reviews its own work in the same context.

## 5. Done

A task is done when the check named in the plan ran and passed.
Report what ran on the DK, what ran on the host or in Docker, and what did not run.
