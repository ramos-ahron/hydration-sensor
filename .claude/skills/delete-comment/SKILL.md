---
name: delete-comment
description: Review the code comments in this repository, sort each one into Tautology, Excuse, Stale or Decision Record, move every Decision Record into an ADR, file an issue for every Excuse, delete the comments and lower the comment ratchet baseline. Use for /delete-comment, when comment_ratchet.py fails in CI, or when a change adds a comment.
---

# Delete comments

The code in this repository has no comments (`docs/adr/0018-the-code-has-no-comments.md`).
The only exception is Kconfig `help` text.
`firmware/tools/comment_ratchet.py` defines what a comment is, and CI fails when a file has more comments than `firmware/tools/comment_baseline.json` allows.
This skill removes comments without losing a reason that a reader needs.

## Scope

Use the files or the diff that the caller names.
Otherwise use every tracked file that `python firmware/tools/comment_ratchet.py` reports.
List files with `git ls-files`, not a plain grep, because ignored build folders under `firmware/tests/*/build` give false hits.

## Steps

1. Find the comments.
   Run `python firmware/tools/comment_ratchet.py --report` for the totals.
   For each file in scope, read every comment together with the code that follows it.
2. Put each comment in one category:
   - **Tautology**: it repeats what the code already shows, including `#endif` labels, section headers and Doxygen blocks that restate the signature.
   - **Excuse**: it lets hacky or unfinished code through, for example a TODO, a magic value explained only in prose, or a workaround that names a ticket as its reason.
   - **Stale**: it refers to code, values or behaviour that no longer exist. Check each named symbol and number against the code.
   - **Decision Record**: it holds a reason that a reader cannot see in the code, for example a hardware fact, a stack behaviour, a thread rule or an accepted trade-off.
   When a comment mixes categories, act on each part.
3. Apply the Chesterton rule to every comment before you delete it.
   Run `git log -S '<distinctive words>' --oneline -- <file>` or `git blame` to find why it was added.
   If you cannot say why it exists, do not delete it. Report it as open.
4. Act on each category:
   - Tautology and Stale: delete.
   - Excuse: delete, and draft a GitHub issue that names the file, the line on the base branch and the code to fix. Search the open and closed issues first, and reuse an existing issue instead of a duplicate.
   - Decision Record: add the reason to an ADR in `docs/adr/`. Extend the ADR of the same area when one exists, else write the next number. Follow `docs/agents/domain.md` and the existing ADRs: a title that states the decision, one sentence per line, glossary terms in bold, and a "Revisit this decision if" line. Check each fact against the current code first, and fix or drop a fact that is wrong.
   - If a fact fits in the code, put it there instead of in an ADR: a unit in a name, an enum value as an expression, a `BUILD_ASSERT`, a test.
5. Ask the user before you file, close or comment on any GitHub issue. Show the list first.
6. Delete the comments with `python firmware/tools/comment_ratchet.py --strip <files>`, then run `git ls-files '*.c' '*.h' | xargs clang-format -i --style=file`.
7. Check that only comments changed:
   - C and headers: `gcc -fpreprocessed -dD -E -P -x c` on the old and the new file, with whitespace removed, gives the same text.
   - Python: `ast.dump()` of the old and the new file, with docstrings removed, is the same.
   - `--strip` puts `pass` in a Python body that had only a docstring. Check each such place.
   - Other files: read the diff.
8. Run `python firmware/tools/comment_ratchet.py --update` to lower the baseline, and then `python firmware/tools/comment_ratchet.py` to check it.
   `--update` refuses a count that is higher than the baseline. Never edit the baseline by hand to raise it.
9. Run the checks that `.coding-standards.md` section 12 lists: the app build with `west build`, the ztest suites with `west twister -T firmware/tests`, and the clang-format check from `.github/workflows/format.yml`.
   A change that removes only comments does not change the image, so the FLASH and RAM sizes must match the build of the base branch.
10. Commit the ADRs, the code changes and the deletion as separate commits.
    The deletion commit says, for each kind of comment, why it existed (the Chesterton note).

## Report

Give the count per category, the ADRs created or changed, the issues filed and closed, the comments kept as open and why, and what was not verified.
