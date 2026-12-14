import argparse
import os
import re
import subprocess
import sys
from collections.abc import Sequence
from dataclasses import dataclass

SUBJECT_MAX_CHARS = 50
AUTOSQUASH_PREFIXES = ("fixup!", "squash!", "amend!")
REVERT_PREFIX = 'Revert "'
AGENT_NAMES = "claude|anthropic|copilot|cursor|codex|openai|chatgpt|gemini|devin|aider|qwen|grok"
SCISSORS_LINE = re.compile(r"^\S -{24} >8 -{24}$", re.MULTILINE)
NEW_COMMIT_LABEL = "new commit"
AGENT_NAME = rf"\b({AGENT_NAMES})(?![a-z])"
AGENT_ATTRIBUTION = re.compile(
    rf"^(co-authored-by:.*{AGENT_NAME}.*|.*generated with .*{AGENT_NAME}.*)$",
    re.IGNORECASE | re.MULTILINE,
)
FIELD_SEPARATOR = "\x00"
RECORD_SEPARATOR = "\x1e"


@dataclass(frozen=True)
class Commit:
    sha: str
    parent_count: int
    message: str
    local: bool = False

    @property
    def subject(self) -> str:
        return self.message.split("\n", 1)[0]


def problems(commit: Commit) -> list[str]:
    found: list[str] = []
    if commit.parent_count > 1:
        found.append("is a merge commit: rebase onto the base branch instead")
    lines = commit.message.split("\n")
    subject = lines[0]
    if not subject.strip():
        found.append("has an empty subject")
        return found
    if subject.startswith(AUTOSQUASH_PREFIXES):
        if not commit.local:
            found.append("is a fixup, squash or amend commit: squash it before the merge")
    else:
        found += subject_problems(subject)
    if len(lines) > 1 and lines[1].strip():
        found.append("has no blank line between the subject and the body")
    if AGENT_ATTRIBUTION.search(commit.message):
        found.append("credits an agent as an author: commits-and-review.md forbids it")
    return found


def subject_problems(subject: str) -> list[str]:
    found: list[str] = []
    if subject[0].islower():
        found.append("has a subject that does not start with a capital letter")
    if subject.endswith("."):
        found.append("has a subject that ends with a period")
    if subject != subject.strip():
        found.append("has a subject with leading or trailing spaces")
    if len(subject) > SUBJECT_MAX_CHARS and not subject.startswith(REVERT_PREFIX):
        found.append(f"has a subject of {len(subject)} characters, over {SUBJECT_MAX_CHARS}")
    return found


def parse_log(output: str) -> list[Commit]:
    commits: list[Commit] = []
    for record in output.split(RECORD_SEPARATOR):
        record = record.lstrip("\n")
        if not record:
            continue
        sha, parents, message = record.split(FIELD_SEPARATOR, 2)
        commits.append(Commit(sha, len(parents.split()), message.rstrip("\n")))
    return commits


def read_commits(revision_range: str) -> list[Commit]:
    log_format = "%H%x00%P%x00%B%x1e"
    output = subprocess.run(
        ["git", "log", f"--format={log_format}", revision_range],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=True,
    ).stdout
    return parse_log(output)


def git_output(*args: str, stdin: str | None = None) -> str:
    return subprocess.run(
        ["git", *args], input=stdin, capture_output=True, text=True, encoding="utf-8", check=True
    ).stdout


def read_message_file(path: str) -> Commit:
    with open(path, encoding="utf-8") as f:
        text = f.read()
    scissors = SCISSORS_LINE.search(text)
    if scissors:
        text = text[: scissors.start()]
    message = git_output("stripspace", "--strip-comments", stdin=text).rstrip("\n")
    merging = subprocess.run(
        ["git", "rev-parse", "-q", "--verify", "MERGE_HEAD"], capture_output=True
    ).returncode
    return Commit(NEW_COMMIT_LABEL, 2 if merging == 0 else 1, message, local=True)


def report(commits: Sequence[Commit], annotate: bool) -> int:
    failures = 0
    for commit in commits:
        for problem in problems(commit):
            prefix = "::error::" if annotate else ""
            print(f"{prefix}{commit.sha[:12]} '{commit.subject}' {problem}")
            failures += 1
    if failures == 0:
        print(f"{len(commits)} commit(s) checked, no problems.")
    return 1 if failures else 0


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Check the commit messages in a revision range against commits-and-review.md."
    )
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument(
        "range", nargs="?", help="git revision range, for example origin/main..HEAD"
    )
    source.add_argument(
        "--message-file", help="a commit message file, as git passes to the commit-msg hook"
    )
    args = parser.parse_args(argv)
    try:
        if args.message_file:
            commits = [read_message_file(args.message_file)]
        else:
            commits = read_commits(args.range)
    except subprocess.CalledProcessError as e:
        what = args.message_file or args.range
        print(f"git {e.cmd[1]} failed for {what}: {e.stderr.strip()}", file=sys.stderr)
        return 2
    except OSError as e:
        print(f"cannot read {args.message_file}: {e.strerror}", file=sys.stderr)
        return 2
    return report(commits, annotate=os.environ.get("GITHUB_ACTIONS") == "true")


if __name__ == "__main__":
    sys.exit(main())
