import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HOOK_REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(HOOK_REPO / "firmware" / "tools"))

import comment_ratchet

FORMAT_SUFFIXES = {".c", ".h", ".cpp", ".hpp"}
FORMAT_WORKFLOW = Path(".github") / "workflows" / "format.yml"
BASELINE = Path("firmware") / "tools" / "comment_baseline.json"


def checkout_of(path):
    result = subprocess.run(
        ["git", "-C", str(path.parent), "rev-parse", "--show-toplevel"],
        capture_output=True,
        text=True,
    )
    return Path(result.stdout.strip()).resolve() if result.returncode == 0 else None


def pinned_clang_format(top):
    workflow = top / FORMAT_WORKFLOW
    if not workflow.exists():
        return None
    found = re.search(r"clang-format==([\d.]+)", workflow.read_text(encoding="utf-8"))
    return found.group(1) if found else None


def clang_format(path, top):
    pinned = pinned_clang_format(top)
    tool = shutil.which("clang-format")
    if not pinned or not tool:
        return f"clang-format {pinned or ''} is not on PATH, so {path.name} was not formatted."
    version = subprocess.run([tool, "--version"], capture_output=True, text=True).stdout
    if pinned not in version:
        return f"clang-format on PATH is not {pinned}, so {path.name} was not formatted."
    subprocess.run([tool, "-i", "--style=file", "--fallback-style=none", str(path)], cwd=top)
    return None


def forbidden_problem(path, top):
    name = path.relative_to(top).as_posix()
    if not comment_ratchet.forbidden([name]):
        return None
    return f"{name}: {comment_ratchet.FORBIDDEN_REASON}"


def comment_problem(path, top):
    name = path.relative_to(top).as_posix()
    if not comment_ratchet.language(name):
        return None
    baseline_file = top / BASELINE
    baseline = json.loads(baseline_file.read_text()) if baseline_file.exists() else {}
    count = len(comment_ratchet.spans(name, path.read_text(encoding="utf-8")))
    allowed = baseline.get(name, 0)
    if count <= allowed:
        return None
    return (
        f"{name} has {count} comments and the baseline allows {allowed}."
        " The code has no comments (.claude/rules/comments.md)."
        " Remove the comment: put a reason in the commit message, a fact in a name, type or test,"
        " and open work in a GitHub issue."
    )


def handle(event):
    file_path = event.get("tool_input", {}).get("file_path")
    if not file_path:
        return None
    path = Path(file_path).resolve()
    if not path.is_file():
        return None
    top = checkout_of(path)
    if top is None:
        return None
    notes = []
    if path.suffix in FORMAT_SUFFIXES:
        note = clang_format(path, top)
        if note:
            notes.append(note)
    problem = forbidden_problem(path, top) or comment_problem(path, top)
    if problem:
        return {"decision": "block", "reason": problem}
    if notes:
        return {
            "hookSpecificOutput": {
                "hookEventName": "PostToolUse",
                "additionalContext": " ".join(notes),
            }
        }
    return None


def selftest():
    with tempfile.TemporaryDirectory() as tmp:
        top = Path(tmp)
        subprocess.run(["git", "init", "-q", str(top)], check=True)
        (top / BASELINE).parent.mkdir(parents=True)
        (top / BASELINE).write_text("{}")
        clean = top / "tools.py"
        clean.write_text("x = 1\n")
        assert handle({"tool_input": {"file_path": str(clean)}}) is None
        dirty = top / "conf.yml"
        dirty.write_text("a: 1  # why\n")
        out = handle({"tool_input": {"file_path": str(dirty)}})
        assert out and out["decision"] == "block" and "conf.yml has 1 comments" in out["reason"]
        (top / BASELINE).write_text('{"conf.yml": 1}')
        assert handle({"tool_input": {"file_path": str(dirty)}}) is None
        kconfig = top / "Kconfig"
        kconfig.write_text('config A\n\tbool "a"\n\thelp\n\t  Text # kept.\n')
        assert handle({"tool_input": {"file_path": str(kconfig)}}) is None
        script = top / "run.ps1"
        script.write_text("Write-Output 1\n")
        out = handle({"tool_input": {"file_path": str(script)}})
        assert out and out["decision"] == "block" and "run.ps1: PowerShell" in out["reason"]
        notes = top / "notes.md"
        notes.write_text("# Title\n")
        assert handle({"tool_input": {"file_path": str(notes)}}) is None
        assert handle({"tool_input": {}}) is None
        assert handle({"tool_input": {"file_path": str(top / "missing.c")}}) is None
    print("selftest ok")
    return 0


def main(argv):
    if argv[:1] == ["--selftest"]:
        return selftest()
    out = handle(json.load(sys.stdin))
    if out:
        print(json.dumps(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
