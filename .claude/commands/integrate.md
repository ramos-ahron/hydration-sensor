---
description: Merge a reviewed branch into the integration branch so that the committed tree is the tree that was verified
argument-hint: "<branch> [target, default the current branch]"
disable-model-invocation: true
allowed-tools: Bash(git status *), Bash(git log *), Bash(git diff *), Bash(git merge-tree *), Bash(git rev-parse *)
---

# Integrate a branch

Arguments: $ARGUMENTS

Current state:

!`git status --short --branch`

The rule: the merge commit holds exactly the tree that the checks ran on.

1. Stop if the working tree has changes to tracked files.
   Take the branch from the first argument and the target from the second, else the current branch.
2. Preview the merge with `git merge-tree --write-tree <target> <branch>`.
   Report each conflict and stop to ask how to resolve it, unless the user already decided.
3. `git switch -c integrate/<short-name> <target>`, then `git merge --no-ff --no-commit <branch>`.
   Resolve conflicts as agreed, and record `git write-tree` as the tested tree.
4. Run the checks on that tree:
   - `/check`.
   - The app build and the suites: on the DK with the `dk-bench` skill or the `hardware-verifier` agent, or on Linux with the commands in `CLAUDE.md`.
     Leave the merge uncommitted while they run, and do not edit files during the run.
5. If a check fails, report it and stop. Do not commit a tree that failed.
6. Commit with a message whose first line is `Merge <branch>: <what the change does>` and whose body is the PR body: summary, agreed behaviour change, evidence with the numbers from step 4, what was not run, and the door and blast radius.
   Check that `git rev-parse HEAD^{tree}` equals the tested tree.
7. Fast-forward the target with `git switch <target>` and `git merge --ff-only integrate/<short-name>`, then delete the integrate branch with `git branch -d`.
8. Do not push. Report the merge commit, the numbers, and what was not run.
