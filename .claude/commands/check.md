---
description: Run the checks that need no board on the working tree (format, comment ratchet, hook and decoder selftests, whitespace) and report each result
allowed-tools: Bash(git status *), Bash(git diff *), Bash(git ls-files *), Bash(python firmware/tools/*), Bash(python .claude/hooks/*), Bash(clang-format *)
---

# Check the working tree

Branch and changes:

!`git status --short --branch`

!`git diff --stat HEAD`

Run each check below from the repo root, also when an earlier one fails.
Use `python3` where `python` does not exist.

1. Format, as CI runs it:
   `git ls-files '*.c' '*.cpp' '*.h' '*.hpp' | xargs -r clang-format --dry-run --Werror --style=file --fallback-style=none`.
   First check that `clang-format --version` is the version that `.github/workflows/format.yml` pins. If it is not, report the format check as not run.
2. `python firmware/tools/comment_ratchet.py --selftest`, then `python firmware/tools/comment_ratchet.py`.
3. `python .claude/hooks/guard_bash.py --selftest` and `python .claude/hooks/after_edit.py --selftest`.
4. `python firmware/tools/ble_decode.py --selftest`, when the diff touches `firmware/src/ble/` or `firmware/tools/ble_decode.py`.
5. `git diff --check HEAD` for whitespace errors and conflict markers.

Report a table with one row per check: PASS, FAIL or NOT RUN, and the line of output that shows it.
For a failure, quote the error and name the file.
Do not fix anything unless the user asked for fixes. Their arguments, if any: $ARGUMENTS

These checks do not build the firmware or run the ztest suites.
Say so at the end, and name what still needs to run: the app build, twister on `native_sim` (CI), and the suites on the DK (`dk-bench` skill).
