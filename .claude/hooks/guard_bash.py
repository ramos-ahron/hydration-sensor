import json
import re
import sys

SEGMENT = r"[^\n;&|]*"
RULES = [
    (
        rf"\bgit\b{SEGMENT}\bpush\b{SEGMENT}(--force\b|--force-with-lease\b|\s-[a-zA-Z]*f[a-zA-Z]*\b|\s\+[\w/.-])",
        "A force push rewrites history that others may have pulled.",
    ),
    (
        rf"\bgit\b{SEGMENT}\breset\b{SEGMENT}--hard\b",
        "git reset --hard discards uncommitted work. Use git stash or a new branch.",
    ),
    (
        rf"\bgit\b{SEGMENT}\bclean\b{SEGMENT}\s-[a-zA-Z]*f",
        "git clean -f deletes untracked files, which may be someone's notes or scripts.",
    ),
    (
        rf"\bgit\b{SEGMENT}\bbranch\b{SEGMENT}\s-D\b",
        "git branch -D deletes a branch with unmerged work. Use git branch -d.",
    ),
    (
        rf"\bgit\b{SEGMENT}\b(checkout|restore)\b(\s+--)?\s+\.(\s|$)",
        "This discards every uncommitted change in the tree. Name the files instead.",
    ),
    (
        r"--no-verify\b",
        "--no-verify skips the hooks that keep the checks honest.",
    ),
    (
        r"(>|\bSet-Content\b|\bOut-File\b|\bAdd-Content\b|\btee\b|\bcp\b|\bmv\b|\bCopy-Item\b|\bMove-Item\b)"
        rf"{SEGMENT}comment_baseline\.json",
        "Only `python firmware/tools/comment_ratchet.py --update` writes the comment baseline,"
        " and it never raises it (.claude/rules/comments.md).",
    ),
]


def reason(command):
    for pattern, why in RULES:
        if re.search(pattern, command):
            return why
    return None


def deny(why):
    return {
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "deny",
            "permissionDecisionReason": f"Blocked by .claude/hooks/guard_bash.py: {why}"
            " Ask the user to run it if it is really needed.",
        }
    }


def selftest():
    blocked = [
        "git push --force origin main",
        "git push -f",
        "git push origin +main",
        "git push --force-with-lease",
        "cd x && git push origin main -fu",
        "git reset --hard HEAD~1",
        "git -C repo reset --hard",
        "git clean -fd",
        "git clean -xdf",
        "git branch -D old",
        "git checkout .",
        "git checkout -- .",
        "git restore .",
        "git commit --no-verify -m x",
        "echo {} > firmware/tools/comment_baseline.json",
        "Set-Content firmware/tools/comment_baseline.json '{}'",
        "cp /tmp/b.json firmware/tools/comment_baseline.json",
    ]
    allowed = [
        "git push origin features/agentic",
        "git status",
        "git reset HEAD file.c",
        "git reset --soft HEAD~1",
        "git clean -n",
        "git branch -d merged",
        "git checkout main",
        "git checkout -- firmware/src/main.c",
        "git restore firmware/src/main.c",
        "git log --format=%H -f",
        "python firmware/tools/comment_ratchet.py --update",
        "cat firmware/tools/comment_baseline.json",
        "git diff firmware/tools/comment_baseline.json",
        "git push origin main && echo -f done",
    ]
    for command in blocked:
        assert reason(command), f"not blocked: {command}"
    for command in allowed:
        assert reason(command) is None, f"blocked: {command}"
    print("selftest ok")
    return 0


def main(argv):
    if argv[:1] == ["--selftest"]:
        return selftest()
    event = json.load(sys.stdin)
    command = event.get("tool_input", {}).get("command", "")
    why = reason(command)
    if why:
        print(json.dumps(deny(why)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
