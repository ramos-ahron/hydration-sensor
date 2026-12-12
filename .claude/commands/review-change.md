---
description: Review the current branch, or the changes since a base you name, with the firmware-reviewer and docs-checker agents in fresh contexts
argument-hint: "[base ref, default main] [issue number]"
allowed-tools: Bash(git status *), Bash(git log *), Bash(git diff *), Bash(git merge-base *), Bash(gh issue view *)
---

# Review a change

Arguments: $ARGUMENTS

1. Take the base from the first argument, else `main`.
   Find the fork point with `git merge-base <base> HEAD`, and list the commits and the changed files since it.
   Include uncommitted changes when `git status` shows any.
2. If an issue number is given, read it with `gh issue view <n> --json number,title,body,comments`.
   Its acceptance criteria are the spec.
3. Start these agents in parallel, each with the base, the fork point, the file list and the spec:
   - `firmware-reviewer`, for correctness, safety, concurrency, errors, interfaces and tests.
   - `docs-checker`, for the README, the glossary and the rule files against the code.
     Do not review the change yourself in this context if you wrote it.
4. Report the findings of each agent apart, most severe first, with `file:line`.
   Mark each finding Critical, Important or Nit.
   Keep only findings that point at a line and say what goes wrong.
5. End with what no agent checked: the board, CI, and anything an agent reported as not run.

Do not edit files, comment on GitHub or commit.
