---
description: Run the checks that need no board on the working tree (format, comment ratchet, Python lint, types and tests, workflow and shell lint, whitespace) and report each result
allowed-tools: Bash(git status *), Bash(git diff *), Bash(git ls-files *), Bash(python firmware/tools/*), Bash(python .claude/hooks/*), Bash(clang-format *), Bash(uv sync *), Bash(uv run *), Bash(bash ci/check_commits.sh *)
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
3. Python, as the `python` job of `.github/workflows/lint.yml` runs it: first `uv sync --all-packages --locked`, then each of
   `uv run ruff check .`, `uv run ruff format --check .`, `uv run mypy` and `uv run pytest`.
   pytest runs the `--selftest` of `ble_decode.py`, `comment_ratchet.py` and both hooks.
4. Workflows and shell scripts, as the `workflows` job of `lint.yml` runs them:
   `uv run actionlint` (it runs shellcheck on each `run:` block), `uv run zizmor --offline .github/workflows`,
   and `git ls-files -z '*.sh' | xargs -0 -r uv run shellcheck`.
   CI runs zizmor online, which adds the audits that need the GitHub API; report the local run as offline.
5. `git diff --check HEAD` for whitespace errors and conflict markers.
6. Commit messages, as the `commits` job of `.github/workflows/pr.yml` checks them: `bash ci/check_commits.sh origin/main..HEAD`.

Report a table with one row per check: PASS, FAIL or NOT RUN, and the line of output that shows it.
For a failure, quote the error and name the file.
Do not fix anything unless the user asked for fixes. Their arguments, if any: $ARGUMENTS

These checks do not build the firmware or run the ztest suites.
Say so at the end, and name what still needs to run: the app build with its size budget and `CONFIG_` check, the `ci/linux-docker.sh` tasks (`twister`, `sanitize`, `tidy`, `fuzz`) in Docker or CI, and the suites on the DK (`dk-bench` skill).
