@AGENTS.md

# Claude Code in this repo

`AGENTS.md` above holds the project instructions for every agent; this file adds only what is specific to Claude Code.
Change a shared instruction in `AGENTS.md`, not here.

## Skills and rules

Before any task that edits files, use the `hs-sdlc` skill (the Skill tool), not only its file. Where installed skills disagree, `hs-sdlc` section 4 decides.
The repo's own skills start with `hs-`, because a personal skill with the same name would run instead of the repo's.
Each rule file in `.claude/rules/` loads by itself when you work on a path its `paths:` header matches; the ones without a header load every time.
Run a review with the `firmware-reviewer` agent or `/review-change`, never in the context that wrote the change.

## Claude Code setup

| Path | What it holds |
|---|---|
| `.claude/settings.json` | Model, permissions and hooks for everyone. Put your own overrides in `.claude/settings.local.json` (git ignores it). |
| `.claude/rules/` | The coding standards, one file per topic, loaded by path. |
| `.claude/commands/` | `/check`, `/review-change`, `/integrate`. |
| `.claude/skills/` | `hs-sdlc` (start of every task), `hs-grill` (align on the plan), `hs-spec` (GitHub issue plus Jira), `hs-diagnose` (bugs), `hs-verify` (claims and numbers), `hs-blast-radius` (what a change breaks), `hs-correct` (make a repeated mistake impossible), `dk-bench` (board work with `ci/verify.sh`), `firmware-tdd` (test list first), `ponytail` (simplest durable design), `github-issues`, `delete-comment`. They load only when the task needs them. Upstream credits are in each `SOURCE.md` and in `THIRD_PARTY_NOTICES.md`. |
| `.claude/agents/` | `firmware-reviewer`, `hardware-verifier`, `docs-checker`. |
| `.claude/hooks/` | `guard_bash.py` blocks destructive git and baseline writes, and asks before a shell write to `AGENTS.md`, `CLAUDE.md` or a team file under `.claude/`; `after_edit.py` formats C files with `uv run clang-format` and reports new comments as you edit. The git hooks in `.githooks/` check again at commit time. |
| `.mcp.json` | The servers in the MCP table of `AGENTS.md`. Each person approves them once and signs in with `/mcp`. GitHub goes through the `gh` CLI. |
| `CLAUDE.local.md` | Your machine and your preferences. It loads after this file, so it wins where the two differ. Git ignores it. |

`.claude/settings.json` asks before an edit to `AGENTS.md`, `CLAUDE.md` or a team file under `.claude/`, and `guard_bash.py` asks before the common shell writes to them; a script that writes the file itself gets past the hook, so the agent-setup rule in `AGENTS.md` still binds.
