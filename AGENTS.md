# Hydration sensor

A wearable that measures hydration by bio-impedance, keeps each result on the device as a **Record**, and delivers the Records to a bonded laptop over BLE.
The firmware is in `firmware/`. `analysis/` holds only an empty README so far.

This file is the instructions for every coding agent (Codex, Gemini CLI, Qwen Code, Cursor, Copilot, Aider, Claude Code) and for people.
Codex, Qwen Code, Cursor and Copilot read it by themselves.
Gemini CLI reads it through `.gemini/settings.json`, Aider through `.aider.conf.yml`, and Claude Code through `CLAUDE.md`, which adds only what is specific to Claude.

Read `GLOSSARY.md` before you work, and use its words.

@GLOSSARY.md

## Tech stack

- nRF Connect SDK v3.2.4 (Zephyr), C11, on the nRF52840 DK (`nrf52840dk/nrf52840`).
- ztest suites in `firmware/tests/`, run by twister on `native_sim/native/64` in CI and in Docker, and on the DK on Windows.
- clang-format and ruff, locked in `uv.lock` and run with `uv run`. Documents name the lock file, never a version.
- Python host tools in `firmware/tools/`, run with `uv`: `ble_decode.py` (BLE central and decoder, uses bleak), `comment_ratchet.py`, `kconfig_refs.py` and `size_budget.py`.
  The root `pyproject.toml` is a uv workspace; ruff, mypy (strict) and pytest check every Python file.
- clang-tidy, locked in the `linux` group of `uv.lock`, through CodeChecker on the app build (`.clang-tidy`), and libFuzzer targets in `firmware/fuzz/`.
- `ci/linux.sh` runs the Linux-only tasks in CI and, through `ci/linux-docker.sh`, in Docker on Windows.
  `ci/flash.sh` and `ci/verify.sh` are bash entry points to the Python in `ci/tools/` (a uv workspace member, tested in `ci/tests/`).
- GitHub Actions: `build.yml`, `format.yml` (clang-format, comment ratchet, hook selftests), `lint.yml` (Python, workflows, shell scripts and git hooks) and `pr.yml` (the `DNM` label and the commit messages of a pull request).
  Every action is pinned by commit SHA (zizmor enforces it), every job has a `timeout-minutes`, and Dependabot (`.github/dependabot.yml`) bumps the actions and the uv lock weekly.
  On a pull request that changes `firmware/`, `ci/`, `build.yml`, `.clang-tidy`, `pyproject.toml` or `uv.lock`, `build.yml` runs the app build, size budget, bench-hook check, clang-tidy, twister, sanitizers and `CONFIG_` check; on other pull requests it runs none of them and passes.
  On a push to `main`, every Monday and on a manual run, it also runs the enum-names-off, bench and Crash-report-off builds, coverage and the three fuzz targets.

## Setup

Install `uv`, then run these once in each clone:

```bash
uv sync --all-packages
git config core.hooksPath .githooks
```

The git hooks in `.githooks/` check every commit, whatever agent or editor made it: clang-format and the comment ratchet before the commit, and the commit message after you write it.
A failing hook prints the command that fixes the problem.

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

On Windows with a DK, `bash ci/verify.sh` runs the app build (in Docker), every suite on the DK, the size budget, the `CONFIG_` check, the comment ratchet and the format check in one command (`.claude/skills/dk-bench/SKILL.md`).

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

## Conventions

The coding standards are the rule files in `.claude/rules/`.
Before you change a file, read every rule file whose paths match it; the files marked "all" apply to every change.
People read the same files.

| File | Applies to | Topic |
|---|---|---|
| `principles.md` | `firmware/**` | Correctness, failures as values, ownership and context, small interfaces, evidence |
| `code-style.md` | `firmware/**/*.{c,h}` | Formatting, files and layout, includes, order in a `.c` file, naming, control flow |
| `api-design.md` | `firmware/src/**/*.{c,h}`, `firmware/tests/**/*.c` | Types, enums, return values, assertions, init, logging |
| `concurrency-and-memory.md` | `firmware/src/**/*.{c,h}` | Thread rules, ISR context, locks, the watchdog, memory and integers |
| `ble-wire-format.md` | `firmware/src/ble/**`, `firmware/src/storage/**`, `firmware/src/crash/crash_report.*`, `firmware/tools/ble_decode.py`, `firmware/tools/crash_decode.py` | The packet layout and the decoder |
| `kconfig-and-devicetree.md` | C, Kconfig, `.conf`, `.overlay` and `CMakeLists.txt` under `firmware/` | Preprocessor, Kconfig, devicetree, bench and test hooks |
| `testing.md` | `firmware/**` | ztest suites, test-first, mutation |
| `comments.md` | all | No comments, and where reasons and facts go instead |
| `commits-and-review.md` | all | Commits, the checklist before you submit, review order |
| `live-docs.md` | all | Where to look up SDK, Zephyr and library facts, and which source wins |

**MUST** is a rule. **SHOULD** is the default; a deviation needs a stated reason in the commit or PR. **MAY** is an allowed option.
A deviation from a MUST rule needs agreement in review and a reason in the commit message.

When sources disagree, this order wins:

1. Correctness and safety of the device (watchdog, battery, measurement lockout).
2. The checked-in tool configuration: `.clang-format`, `.gitattributes`, `uv.lock`, and the CI workflows.
3. The rule files.
4. Existing code nearby. Existing code is not a precedent.

If a rule and a tool setting disagree, fix one of them in its own commit.
Legacy code that breaks a rule MAY stay until you touch it; code you add or change MUST follow the rules.
Change a rule by PR, and change the tool setting it maps to in the same PR.
When a pattern shows up in several places and works, add it to a rule file.

Design test: can a new team member tell what this code owns, which context it runs in, how it fails, and what must stay true, without reading other files? If not, fix the names or the interface.

Four rules apply everywhere:

- The code has no comments. A reason goes into the commit message, a fact into a name or a test, open work into an issue. CI and the pre-commit hook count comments.
- A function that can fail returns `0` or a negative errno. Units go in names (`_ms`, `_mv`).
- Never report a check as passed unless you ran it. Say what ran on the DK and what did not.
- A new script is a bash `.sh` file that runs in Git Bash, on Linux and on macOS. Never add a `.ps1`. Work that bash cannot do portably (JSON, serial ports, ELF files) goes into Python in `ci/tools/` or next to the script, behind a short `.sh` entry point, and the Python has pytest tests.

A commit subject is at most 50 characters, and no commit credits an agent as an author (`commits-and-review.md`).

## Workflow

Before any task that edits files, read `.claude/skills/hs-sdlc/SKILL.md` and follow it: align with the user at the depth the tier needs, tier the work (Light / Medium / Hard / Critical), and work the phases for that tier.
Where it names another skill, agent or command, read that file and follow its steps.
Where a step says to run a check in a fresh context or with a subagent, start a new session for it, or ask the user to, so the author does not review its own work.

| Task | File to follow |
|---|---|
| Start of any task that edits files | `.claude/skills/hs-sdlc/SKILL.md` |
| Align on a plan | `.claude/skills/hs-grill/SKILL.md` |
| Write a spec (GitHub issue plus Jira) | `.claude/skills/hs-spec/SKILL.md` |
| A bug, crash or failing test | `.claude/skills/hs-diagnose/SKILL.md` |
| A claim about a number (time, size, current, stack) | `.claude/skills/hs-verify/SKILL.md` |
| What a change breaks elsewhere | `.claude/skills/hs-blast-radius/SKILL.md` |
| A mistake the user corrects a second time | `.claude/skills/hs-correct/SKILL.md` |
| Tests first, test list | `.claude/skills/firmware-tdd/SKILL.md` |
| Build, flash and test on the DK | `.claude/skills/dk-bench/SKILL.md` |
| Choose the simplest durable design | `.claude/skills/ponytail/SKILL.md` |
| GitHub issues and the Jira link | `.claude/skills/github-issues/SKILL.md` |
| Review the comments that remain | `.claude/skills/delete-comment/SKILL.md` |
| Run the checks that need no board | `.claude/commands/check.md` |
| Review a change | `.claude/agents/firmware-reviewer.md` (firmware), `.claude/commands/review-change.md` |
| Check that the docs match the code | `.claude/agents/docs-checker.md` |
| Verify on the board | `.claude/agents/hardware-verifier.md` |

These files were written for Claude Code: where one names a Claude tool (a skill, a subagent, a slash command), do the same step with what your agent has.
Where a skill says to write an ADR, put the reason in the commit message or the rule in `.claude/rules/`.

## Change-safety rules (override any skill that disagrees)

- Hyrum: before changing anything observable outside this module, list who can observe it. If anyone outside this repo can, stop and treat it as Hard tier.
- Beyonce: every behavior change ships with a test at an agreed seam. No test beats a bad test, but "no test" must be argued in the PR.
- Chesterton: before deleting code, state why it exists (`git blame`, `git log -S`). If you cannot, do not delete it; flag it.
- Deletion principles (Laziness Protocol, Subtract Before You Add, Migrate Callers Then Delete) apply only after the Chesterton check, and only to callers you can grep.
- Reversible code changes: proceed and show the result. Product decisions, public contracts, data, deploys, force-push: ask first.
- Never run `git push --force`, `git reset --hard`, `git clean` or a branch delete without the user's approval, and never bypass a git hook with `--no-verify`.
- Agent setup: change `AGENTS.md`, `CLAUDE.md`, a tracked file under `.claude/` (settings, rules, skills, agents, commands, hooks) or an agent's settings file (`.gemini/`, `.aider.conf.yml`) only when the task needs it, and only after the user approves that change. Your ignored local files (`.claude/settings.local.json`, `CLAUDE.local.md`) are not covered.

## Issues and Jira

Issues are tracked in GitHub Issues for `ramos-ahron/hydration-sensor` via the `gh` CLI. `.claude/skills/github-issues/SKILL.md` has every operation.
Ask before you create, comment on, or close an issue.
External PRs are not a request surface.

The team also uses Jira: project `KAN` ("HydroSense") on `hydrosense-uofc.atlassian.net`.
Jira is in addition to GitHub Issues, not instead of it.
When a task names a Jira key (`KAN-<n>`) or asks for Jira, read and update the Jira issue as well, and link it with the GitHub issue or PR in both directions.
Ask before you create, edit, transition, or comment on a Jira issue, as for GitHub.

The five default triage labels are used as-is: `needs-triage` (a maintainer must evaluate it), `needs-info` (waiting on the reporter), `ready-for-agent` (fully specified, ready for an AFK agent), `ready-for-human` (needs a person to implement), `wontfix` (will not be actioned).
When a skill names a triage role, use the label of the same name.

Single-context: one `GLOSSARY.md` at the repo root, and no ADRs.
Before exploring, read the glossary and the rule files for the paths you will change.
Use the glossary's terms in issue titles, proposals, hypotheses and test names, and not the synonyms it lists under _Avoid_.
A concept that is not in the glossary is either language the project does not use, or a gap to note in an issue.
If your output contradicts a rule in `.claude/rules/`, say so explicitly instead of silently overriding it.

## MCP servers

`.mcp.json` configures these for Claude Code and for Copilot in VS Code.
With another agent, add the ones you need to that agent's own MCP settings; do not commit them.

| Server | URL | Sign-in | Use |
|---|---|---|---|
| `atlassian` | `https://mcp.atlassian.com/v2/mcp` | Atlassian account | Jira project `KAN` |
| `nordic` | `https://aidev.nordicsemi.com/mcp` | myNordic | nRF Connect SDK docs, DevAcademy, DevZone, Kconfig lookup |
| `zephyr-docs` | `https://zephyrproject.mcp.kapa.ai` | Kapa | Zephyr docs, source, issues and pull requests (indexes `main`) |
| `context7` | `https://mcp.context7.com/mcp` | none | Python library docs (bleak, pytest, mypy, ruff, uv) |

`.claude/rules/live-docs.md` says which source wins when they disagree.

## Browser chat without the repo

A chat assistant that cannot open the repo knows only what you paste.
Paste `AGENTS.md`, `GLOSSARY.md` and the rule files that apply to the paths you are changing (the table under Conventions), then the code.
Commit what it gives you through the git hooks above, so the checks still run.
