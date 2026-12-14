# Commits and review

## Commits

- One logical change per commit. Formatting-only changes go in their own commit.
- Subject line in the imperative, capitalized, no trailing period, at most 50 characters
  ("Add STATE_EVENT_BATTERY_CHANGED", "Debounce button and use a 2s long press").
  A `Revert "..."` subject that git writes may be longer.
- Add a body when the _why_ is not obvious from the subject.
- A commit that deletes code says "Removed X; it existed because Y" (the Chesterton note).
- Do not commit build output (`firmware/build/`, `firmware/tests/*/build/`), editor files, `CLAUDE.local.md`, `.claude/settings.local.json`, or secrets.
- Do not add an agent name or a `Co-Authored-By` line for an agent.
- `ci/check_commits.sh` checks a range in CI (`pr.yml`): no merge, fixup or squash commits, a capitalized subject of at most 50 characters with no trailing period, a blank line before the body, and no agent credit.
  With `--message-file` it checks one message the same way, as git passes it to a commit-msg hook.
  It cannot check the imperative mood; review does.
- The git hooks in `.githooks/` run the same checks before a commit lands, whatever agent or editor made it: clang-format and the comment ratchet on pre-commit, the message check on commit-msg.
  Turn them on once in each clone with `git config core.hooksPath .githooks`; they need `uv` on PATH.
  They check the files on disk, not only what is staged, and CI still checks everything.
- The `DNM` label blocks the merge of a pull request until someone removes it.

## Keeping a branch current

- Never merge `main` into a branch, and never use the "Update branch" button.
  Both add a merge commit, and the `commits` check fails on it.
- When `main` moves ahead, rebase and push with a lease:

```bash
git fetch origin
git rebase origin/main
git push --force-with-lease origin features/<name>
```

- Use `--force-with-lease`, never `--force`.
  It refuses the push when someone else pushed to the branch since your last fetch.
- One person works on each `features/` branch.
  After a rebase, a second person's commits on the same branch are overwritten.
- Fix a rebase conflict in the commit that caused it, then run `git rebase --continue`.
  `git rebase --abort` returns the branch to where it was.
- Run `git config pull.rebase true` once in each clone, so `git pull` rebases instead of creating a merge commit.
- The ruleset requires the branch to be up to date with `main` before it can merge.
- Merge a pull request with "Rebase and merge".
  The repository settings turn the other methods off.

## Before you submit

- [ ] `uv run clang-format` reports no changes.
- [ ] Each `.c` file follows the order in `code-style.md`, and public functions match the header order.
- [ ] The firmware builds for `nrf52840dk/nrf52840` and twister passes on `native_sim`.
- [ ] Every new public function has a module prefix.
- [ ] Every `CONFIG_` symbol that the code uses exists in `Kconfig` (or upstream). `kconfig_refs.py` checks this in CI and in `ci/verify.sh`.
- [ ] clang-tidy reports nothing (`bash ci/linux-docker.sh tidy`). A report that is correct code goes into `ci/codechecker_review.yaml` by hash, with the reason.
- [ ] Every failing call is handled or cast to `(void)` on purpose.
- [ ] State that is shared between contexts is protected, and ISR paths do not block.
- [ ] No heap, no magic numbers, units in names.
- [ ] The README and the rule files match the new behaviour.
- [ ] `python firmware/tools/comment_ratchet.py` passes.
- [ ] `bash ci/check_commits.sh origin/main..HEAD` passes.
- [ ] The image fits `firmware/size_budget.json`, or the commit raises the budget and says why.
- [ ] Hardware testing (or its absence) is stated.

The `/check` command runs the checks that do not need the board.

## Review priorities

Review in this order: (1) correctness and device safety, (2) concurrency and context, (3) error
handling, (4) interfaces and module boundaries, (5) tests, (6) readability. The formatter handles
layout, so do not spend review time on it.

The author does not review its own work in the same context.
Use the `firmware-reviewer` agent or `/review-change`.
