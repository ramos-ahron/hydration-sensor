set -euo pipefail

TOOLS=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
unset PYTHONHOME PYTHONPATH

usage() {
    echo "usage: git_hooks.sh pre-commit" >&2
    echo "       git_hooks.sh commit-msg <message file>" >&2
    exit 2
}

need_uv() {
    command -v uv >/dev/null && return 0
    echo "$1: uv is not on PATH, so the hook cannot run the checks." >&2
    echo "Install uv (https://docs.astral.sh/uv/getting-started/installation/), then run: uv sync --all-packages" >&2
    exit 1
}

pre_commit() {
    local failed=0
    if ! git diff --cached --name-only -z --diff-filter=ACMR -- '*.c' '*.cpp' '*.h' '*.hpp' |
        xargs -0 -r uv run --project "$TOOLS" --locked --quiet \
            clang-format --dry-run --Werror --style=file --fallback-style=none; then
        echo "pre-commit: the staged C files differ from .clang-format. Fix them from the repo root, then git add them:" >&2
        echo "  git diff --cached --name-only -z --diff-filter=ACMR -- '*.c' '*.cpp' '*.h' '*.hpp' | xargs -0 -r uv run clang-format -i --style=file --fallback-style=none" >&2
        failed=1
    fi
    if ! uv run --project "$TOOLS" --locked --quiet python "$TOOLS/firmware/tools/comment_ratchet.py"; then
        echo "pre-commit: the code has no comments (.claude/rules/comments.md)." >&2
        echo "  Put a reason in the commit message, a fact in a name, type or test, and open work in a GitHub issue." >&2
        failed=1
    fi
    return "$failed"
}

commit_msg() {
    [ -n "${1:-}" ] || usage
    if ! bash "$TOOLS/ci/check_commits.sh" --message-file "$1"; then
        local saved
        saved="$(cd "$(dirname "$1")" && { pwd -W 2>/dev/null || pwd; })/$(basename "$1")"
        echo "commit-msg: your message is saved. Run the same git commit again with: -e -F \"$saved\"" >&2
        return 1
    fi
}

case "${1:-}" in
    pre-commit)
        need_uv pre-commit
        pre_commit
        ;;
    commit-msg)
        need_uv commit-msg
        commit_msg "${2:-}"
        ;;
    *) usage ;;
esac
