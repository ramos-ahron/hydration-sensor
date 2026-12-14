# Hydration sensor

A wearable that measures hydration by bio-impedance, keeps each result on the device as a **Record**, and delivers the Records to a bonded laptop over BLE.
The firmware is in `firmware/`. `analysis/` holds only an empty README so far.

## Tech stack

- nRF Connect SDK v3.2.4 (Zephyr), C11, on the nRF52840 DK (`nrf52840dk/nrf52840`).
- ztest suites in `firmware/tests/`, run by twister on `native_sim/native/64` in CI and in Docker, and on the DK on Windows.
- clang-format and ruff, locked in `uv.lock` and run with `uv run`. Documents name the lock file, never a version.
- Python host tools in `firmware/tools/`, run with `uv`: `ble_decode.py` (BLE central and decoder, uses bleak), `comment_ratchet.py`, `kconfig_refs.py` and `size_budget.py`.
  The root `pyproject.toml` is a uv workspace; ruff, mypy (strict) and pytest check every Python file.
- clang-tidy, locked in the `linux` group of `uv.lock`, through CodeChecker on the app build (`.clang-tidy`), and libFuzzer targets in `firmware/fuzz/`.
- `ci/linux.sh` runs the Linux-only tasks in CI and, through `ci/linux-docker.sh`, in Docker on Windows.
  `ci/flash.sh` and `ci/verify.sh` are bash entry points to the Python in `ci/tools/` (a uv workspace member, tested in `ci/tests/`).
- GitHub Actions: `build.yml`, `format.yml` (clang-format, comment ratchet, hook selftests), `lint.yml` (Python, workflows, shell scripts) and `pr.yml` (the `DNM` label and the commit messages of a pull request).
  Every action is pinned by commit SHA (zizmor enforces it), every job has a `timeout-minutes`, and Dependabot (`.github/dependabot.yml`) bumps the actions and the uv lock weekly.
  On a pull request that changes `firmware/`, `ci/`, `build.yml`, `.clang-tidy`, `pyproject.toml` or `uv.lock`, `build.yml` runs the app build, size budget, bench-hook check, clang-tidy, twister, sanitizers and `CONFIG_` check; on other pull requests it runs none of them and passes.
  On a push to `main`, every Monday and on a manual run, it also runs the enum-names-off, bench and Crash-report-off builds, coverage and the three fuzz targets.

## Commands

```bash
west build -p always -b nrf52840dk/nrf52840 firmware
west build -p always -b nrf52840dk/nrf52840 firmware -- -DEXTRA_CONF_FILE=prj_bench.conf
west twister -T firmware/tests -p native_sim/native/64 --inline-logs
git ls-files '*.c' '*.cpp' '*.h' '*.hpp' | xargs -r uv run clang-format --dry-run --Werror --style=file --fallback-style=none
python firmware/tools/comment_ratchet.py
bash ci/check_commits.sh origin/main..HEAD
python firmware/tools/ble_decode.py --selftest
uv run pytest
```

On Windows with Docker Desktop, `ci/linux-docker.sh` runs the tasks that need Linux.
Run the `ci/` scripts from the repo root in Git Bash: in PowerShell, `bash` can start WSL instead.
Run `setup` once, then `twister`, `sanitize`, `coverage`, `fuzz packet`, `fuzz log`, `fuzz report`, `tidy` or `build`, and flash a `build` image with `ci/flash.sh`:

```bash
bash ci/linux-docker.sh setup
bash ci/linux-docker.sh sanitize
bash ci/linux-docker.sh build
bash ci/flash.sh
```

To build and flash the app on Windows, use `bash ci/linux-docker.sh build` and `bash ci/flash.sh` instead of `west build` and `west flash`: they are faster and need no toolchain environment.
`bash ci/flash.sh --erase-all` also deletes the Log and the bonds; ask first.
`ci/flash.sh` and `ci/verify.sh` take `--help`.

On Windows with a DK, `bash ci/verify.sh` runs the app build (in Docker), every suite on the DK, the size budget, the `CONFIG_` check, the comment ratchet and the format check in one command (see the `dk-bench` skill).
Machine paths and personal preferences belong in `CLAUDE.local.md`.

## Architecture

- `main.c` starts the modules and runs the state machine loop on the main thread.
  Only that thread changes state machine data; other contexts post events with `fsm_post()`.
- `fsm/` has one file pair per state: BOOT, FAULT, IDLE, MEASURING, PROCESSING, ERROR, PAIRING, SLEEP and SHUTDOWN.
  The BLE link is a flag in the Uplink, not a state.
  `docs/state_machine.puml` is the diagram.
- `uplink/uplink.c` is the **Uplink**: it sends unsent Records from the **Log** one at a time, at least once, oldest first.
- `pipeline/` runs a measurement on its own work queue and produces a Record or a **Reject** through `bioz/` and `sensors/`.
- `storage/record.c` is the **Log**, a ring of Records in flash.
- `ble/` is the GATT service and the packet format; `PACKET_FIELDS` in `ble/packet.h` is the only layout definition.
- `safety/` owns the watchdog (fed from boot), the battery level and the VBUS measurement lockout.
- Bench and test hooks are kept out of the device image by Kconfig, and CI checks the image with `nm`.

`docs/OPERATIONS.md` records every performance measurement and what the team decided from it: the time before, the proposal, the time after, and whether it was kept.
Read it before you propose an optimization, and add an entry when you measure one.

The repository has no ADRs.
The reason for a change is in its commit message (`git log -S`, `git blame`), and rules that later changes must follow are in `.claude/rules/`.

Use the words in the glossary below.

@GLOSSARY.md

## Conventions

The coding standards are the rule files in `.claude/rules/`.
Each loads when you work on a matching path, and people read the same files.

| File | Topic |
|---|---|
| `principles.md` | Correctness, failures as values, ownership and context, small interfaces, evidence |
| `code-style.md` | Formatting, files and layout, includes, order in a `.c` file, naming, control flow |
| `api-design.md` | Types, enums, return values, assertions, init, logging |
| `concurrency-and-memory.md` | Thread rules, ISR context, locks, the watchdog, memory and integers |
| `ble-wire-format.md` | The packet layout and the decoder |
| `kconfig-and-devicetree.md` | Preprocessor, Kconfig, devicetree, bench and test hooks |
| `comments.md` | No comments, and where reasons and facts go instead |
| `testing.md` | ztest suites, test-first, mutation |
| `commits-and-review.md` | Commits, the checklist before you submit, review order |
| `live-docs.md` | Where to look up SDK, Zephyr and library facts, and which source wins |

**MUST** is a rule. **SHOULD** is the default; a deviation needs a stated reason in the commit or PR. **MAY** is an allowed option.
A deviation from a MUST rule needs agreement in review and a reason in the commit message.

When sources disagree, this order wins:

1. Correctness and safety of the device (watchdog, battery, measurement lockout).
2. The checked-in tool configuration: `.clang-format`, `.gitattributes`, and the CI workflows.
3. The rule files.
4. Existing code nearby. Existing code is not a precedent.

If a rule and a tool setting disagree, fix one of them in its own commit.
Legacy code that breaks a rule MAY stay until you touch it; code you add or change MUST follow the rules.
Change a rule by PR, and change the tool setting it maps to in the same PR.
When a pattern shows up in several places and works, add it to a rule file.

Design test: can a new team member tell what this code owns, which context it runs in, how it fails, and what must stay true, without reading other files? If not, fix the names or the interface.

Four rules apply everywhere:

- The code has no comments. A reason goes into the commit message, a fact into a name or a test, open work into an issue. CI and the `after_edit.py` hook count comments.
- A function that can fail returns `0` or a negative errno. Units go in names (`_ms`, `_mv`).
- Never report a check as passed unless you ran it. Say what ran on the DK and what did not.
- A new script is a bash `.sh` file that runs in Git Bash, on Linux and on macOS. Never add a `.ps1`. Work that bash cannot do portably (JSON, serial ports, ELF files) goes into Python in `ci/tools/` or next to the script, behind a short `.sh` entry point, and the Python has pytest tests.

## AI SDLC

Before any task that edits files, use the `hs-sdlc` skill: align with the user at the depth the tier needs (`hs-grill` from Medium up), tier the work (Light / Medium / Hard / Critical), and follow its phase table. Where installed skills disagree, `hs-sdlc` section 4 decides.
The repo's own skills start with `hs-`, because a personal skill with the same name would run instead of the repo's.
Where a skill says to write an ADR, put the reason in the commit message or the rule in `.claude/rules/`.

## Change-safety rules (override any skill that disagrees)
- Hyrum: before changing anything observable outside this module, list who can observe it. If anyone outside this repo can, stop and treat it as Hard tier.
- Beyonce: every behavior change ships with a test at an agreed seam. No test beats a bad test, but "no test" must be argued in the PR.
- Chesterton: before deleting code, state why it exists (git blame, /why). If you cannot, do not delete it; flag it.
- Deletion principles (Laziness Protocol, Subtract Before You Add, Migrate Callers Then Delete) apply only after the Chesterton check, and only to callers you can grep.
- Reversible code changes: proceed and show the result. Product decisions, public contracts, data, deploys, force-push: ask first.
- Agent setup: change `CLAUDE.md` or a tracked file under `.claude/` (settings, rules, skills, agents, commands, hooks) only when the task needs it, and only after the user approves that change. `.claude/settings.json` asks before such an edit, and `guard_bash.py` asks before the common shell writes; a script that writes the file itself gets past the hook, so the rule still binds. Your ignored `.claude/settings.local.json` and `CLAUDE.local.md` are not covered.

## Agent skills

### Issue tracker

Issues are tracked in GitHub Issues for `ramos-ahron/hydration-sensor` via the `gh` CLI. The `github-issues` skill (`.claude/skills/github-issues/SKILL.md`) has every operation.
Ask before you create, comment on, or close an issue.
External PRs are not a request surface.

The team also uses Jira: project `KAN` ("HydroSense") on `hydrosense-uofc.atlassian.net`, through the Atlassian MCP server (`.mcp.json`, or your own Atlassian connector).
Jira is in addition to GitHub Issues, not instead of it.
When a task names a Jira key (`KAN-<n>`) or asks for Jira, read and update the Jira issue as well, and link it with the GitHub issue or PR in both directions.
Ask before you create, edit, transition, or comment on a Jira issue, as for GitHub.

### Triage labels

The five default triage labels are used as-is: `needs-triage` (a maintainer must evaluate it), `needs-info` (waiting on the reporter), `ready-for-agent` (fully specified, ready for an AFK agent), `ready-for-human` (needs a person to implement), `wontfix` (will not be actioned).
When a skill names a triage role, use the label of the same name.

### Domain docs

Single-context: one `GLOSSARY.md` at the repo root, and no ADRs.
Before exploring, read the glossary (loaded above) and the rule files for the paths you will change.
Use the glossary's terms in issue titles, proposals, hypotheses and test names, and not the synonyms it lists under _Avoid_.
A concept that is not in the glossary is either language the project does not use, or a gap to note for `/domain-modeling`.
If your output contradicts a rule in `.claude/rules/`, say so explicitly instead of silently overriding it.

## Claude Code setup in this repo

| Path | What it holds |
|---|---|
| `.claude/settings.json` | Model, permissions and hooks for everyone. Put your own overrides in `.claude/settings.local.json` (git ignores it). |
| `.claude/rules/` | The coding standards, one file per topic, loaded by path. |
| `.claude/commands/` | `/check`, `/review-change`, `/integrate`. |
| `.claude/skills/` | `hs-sdlc` (start of every task), `hs-grill` (align on the plan), `hs-spec` (GitHub issue plus Jira), `hs-diagnose` (bugs), `hs-verify` (claims and numbers), `hs-blast-radius` (what a change breaks), `hs-correct` (make a repeated mistake impossible), `dk-bench` (board work with `ci/verify.sh`), `firmware-tdd` (test list first), `ponytail` (simplest durable design), `github-issues`, `delete-comment`. They load only when the task needs them. Upstream credits are in each `SOURCE.md` and in `THIRD_PARTY_NOTICES.md`. |
| `.claude/agents/` | `firmware-reviewer`, `hardware-verifier`, `docs-checker`. |
| `.claude/hooks/` | `guard_bash.py` blocks destructive git and baseline writes, and asks before a shell write to `CLAUDE.md` or a team file under `.claude/`; `after_edit.py` formats C files and reports new comments. |
| `.mcp.json` | The Atlassian (Jira) MCP server and the live-docs servers `nordic`, `zephyr-docs` and `context7` (see `.claude/rules/live-docs.md`). Each person approves them once and signs in with `/mcp`. GitHub goes through the `gh` CLI. |
| `CLAUDE.local.md` | Your machine and your preferences. It loads after this file, so it wins where the two differ. Git ignores it. |
