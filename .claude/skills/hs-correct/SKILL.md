---
name: hs-correct
description: Use when the user corrects the same kind of mistake a second time in this repo, or says correct, make this mistake impossible, or why do agents keep doing this. Groups repeated mistakes into classes and fixes each one at the highest level that works - design, types, a build or CI check, a test - before a rule in prose.
---

# Make a repeated mistake impossible

Assume every contributor is an agent that sees only the files it opened, copies the nearest example and takes the shortest path that compiles.
Change the repo so that a change that looks right from one file is right for the whole repo.

## Find the mistake classes

Read the recent commits and reverts, review comments on pull requests (`gh pr view <n> --comments`), the corrections in this session, and `.claude/rules/`.
Group the mistakes into classes. A class counts once it has happened twice.

## Fix each class at the highest level that works

1. **Design**: one owner for each piece of state and one way to do each task. Hide internals so a wrong include fails, and replace a list kept by hand in two places with one source.
2. **Types and the build**: an enum without `default:`, a `BUILD_ASSERT`, a Kconfig `depends on`, a unit in a name.
3. **A check whose error names the fix**: a CI step, a host script with a `--selftest`, or a hook, like `comment_ratchet.py`, `kconfig_refs.py`, the `nm` check on the device image, or `guard_bash.py`.
   If the pattern is already common, fail only when a change adds more of it.
4. **A test** at the module's seam (`firmware-tdd`).
5. **A rule in `.claude/rules/`, last**, and only for a judgment call that nothing can check.

Changes to `.claude/` (hooks, rules, skills), `AGENTS.md` and `CLAUDE.md` need the user's approval first.

## Prove and land

- Prove each new check fails on a real past mistake: apply that mistake in a scratch copy and run the check.
- Run the same command locally and in CI.
- One commit for each class. The message names the mistake, its evidence, and why a higher level did not work.

## Report

Each class with its evidence, the level you chose, why a higher level did not work, and the proof that the check fails.
