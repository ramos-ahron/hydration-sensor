## AI SDLC

Before any coding task, use the `ai-sdlc` skill: tier the work (Light / Medium / Hard / Critical) and follow its phase and review table. Where installed skills disagree, `ai-sdlc` section 4 decides.

## Change-safety rules (override any skill that disagrees)
- Hyrum: before changing anything observable outside this module, list who can observe it. If anyone outside this repo can, stop and treat it as Hard tier.
- Beyonce: every behavior change ships with a test at an agreed seam. No test beats a bad test, but "no test" must be argued in the PR.
- Chesterton: before deleting code, state why it exists (git blame, /why). If you cannot, do not delete it; flag it.
- Deletion principles (Laziness Protocol, Subtract Before You Add, Migrate Callers Then Delete) apply only after the Chesterton check, and only to callers you can grep.
- Reversible code changes: proceed and show the result. Product decisions, public contracts, data, deploys, force-push: ask first.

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
| `.claude/skills/` | `dk-bench` (board work and `verify.ps1`), `firmware-tdd` (test list first), `ponytail` (simplest durable design), `github-issues`, `delete-comment`. They load only when the task needs them. |
| `.claude/agents/` | `firmware-reviewer`, `hardware-verifier`, `docs-checker`. |
| `.claude/hooks/` | `guard_bash.py` blocks destructive git and baseline writes; `after_edit.py` formats C files and reports new comments. |
| `.mcp.json` | The Atlassian (Jira) MCP server. Each person approves it once and signs in with `/mcp`. GitHub goes through the `gh` CLI. |
| `CLAUDE.local.md` | Your machine and your preferences. It loads after this file, so it wins where the two differ. Git ignores it. |
