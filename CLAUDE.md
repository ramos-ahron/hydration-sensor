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

Issues are tracked in GitHub Issues for `ramos-ahron/hydration-sensor` via the `gh` CLI. See `docs/agents/issue-tracker.md`.

### Triage labels

The five default triage labels are used as-is (`needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`). See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: one `GLOSSARY.md` and `docs/adr/` at the repo root. See `docs/agents/domain.md`.
