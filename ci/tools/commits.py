import argparse
import os
import re
import subprocess
import sys
from collections.abc import Sequence
from dataclasses import dataclass

SUBJECT_MAX_CHARS = 72
AUTOSQUASH_PREFIXES = ("fixup!", "squash!", "amend!")
REVERT_PREFIX = 'Revert "'
AGENT_NAMES = "claude|anthropic|copilot|cursor|codex|openai|chatgpt|gemini|devin|aider"
AGENT_ATTRIBUTION = re.compile(
    rf"^(co-authored-by:.*\b({AGENT_NAMES})\b.*|.*generated with .*\b({AGENT_NAMES})\b.*)$",
    re.IGNORECASE | re.MULTILINE,
)
FIELD_SEPARATOR = "\x00"
RECORD_SEPARATOR = "\x1e"


@dataclass(frozen=True)
class Commit:
    sha: str
    parent_count: int
    message: str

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
        found.append("is a fixup, squash or amend commit: squash it before the merge")
    elif subject[0].islower():
        found.append("has a subject that does not start with a capital letter")
    if subject.endswith("."):
        found.append("has a subject that ends with a period")
    if subject != subject.strip():
        found.append("has a subject with leading or trailing spaces")
    if len(subject) > SUBJECT_MAX_CHARS and not subject.startswith(REVERT_PREFIX):
        found.append(f"has a subject of {len(subject)} characters, over {SUBJECT_MAX_CHARS}")
    if len(lines) > 1 and lines[1].strip():
        found.append("has no blank line between the subject and the body")
    if AGENT_ATTRIBUTION.search(commit.message):
        found.append("credits an agent as an author: commits-and-review.md forbids it")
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
    parser.add_argument("range", help="git revision range, for example origin/main..HEAD")
    args = parser.parse_args(argv)
    try:
        commits = read_commits(args.range)
    except subprocess.CalledProcessError as e:
        print(f"git log {args.range} failed: {e.stderr.strip()}", file=sys.stderr)
        return 2
    return report(commits, annotate=os.environ.get("GITHUB_ACTIONS") == "true")


if __name__ == "__main__":
    sys.exit(main())
