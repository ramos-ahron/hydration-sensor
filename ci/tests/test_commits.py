import subprocess
from pathlib import Path

import pytest

from ci.tools import commits
from ci.tools.commits import Commit


def commit(message: str, parent_count: int = 1) -> Commit:
    return Commit("0123456789abcdef", parent_count, message)


def test_good_subject_with_body_has_no_problems() -> None:
    assert commits.problems(commit("Add the DNM check\n\nIt blocks a merge.")) == []


def test_subject_that_starts_with_a_digit_or_symbol_is_allowed() -> None:
    assert commits.problems(commit("`hs ble stat` shows the MTU")) == []


def test_merge_commit_is_rejected() -> None:
    assert commits.problems(commit("Merge branch 'main'", parent_count=2)) == [
        "is a merge commit: rebase onto the base branch instead"
    ]


def test_lowercase_subject_is_rejected() -> None:
    assert commits.problems(commit("add a check")) == [
        "has a subject that does not start with a capital letter"
    ]


def test_subject_with_a_trailing_period_is_rejected() -> None:
    assert commits.problems(commit("Add a check.")) == ["has a subject that ends with a period"]


def test_subject_at_the_limit_passes_and_one_over_fails() -> None:
    at_limit = "A" * commits.SUBJECT_MAX_CHARS
    assert commits.problems(commit(at_limit)) == []
    assert commits.problems(commit(at_limit + "b")) == [
        f"has a subject of {commits.SUBJECT_MAX_CHARS + 1} characters, "
        f"over {commits.SUBJECT_MAX_CHARS}"
    ]


def test_subject_of_50_characters_passes_and_51_fails() -> None:
    assert commits.problems(commit("A" * 50)) == []
    assert commits.problems(commit("A" * 51)) == ["has a subject of 51 characters, over 50"]


def test_revert_subject_from_git_may_exceed_the_limit() -> None:
    reverted = "A" * commits.SUBJECT_MAX_CHARS
    assert commits.problems(commit(f'Revert "{reverted}"')) == []


def test_subject_with_trailing_space_is_rejected() -> None:
    assert commits.problems(commit("Add a check ")) == [
        "has a subject with leading or trailing spaces"
    ]


def test_empty_subject_is_rejected() -> None:
    assert commits.problems(commit("\n\nBody only")) == ["has an empty subject"]


@pytest.mark.parametrize("prefix", ["fixup!", "squash!", "amend!"])
def test_autosquash_commit_is_rejected(prefix: str) -> None:
    assert commits.problems(commit(f"{prefix} Add a check")) == [
        "is a fixup, squash or amend commit: squash it before the merge"
    ]


def test_body_without_a_blank_line_is_rejected() -> None:
    assert commits.problems(commit("Add a check\nIt blocks a merge.")) == [
        "has no blank line between the subject and the body"
    ]


@pytest.mark.parametrize(
    "line",
    [
        "Co-Authored-By: Claude <noreply@anthropic.com>",
        "co-authored-by: Copilot <copilot@github.com>",
        "Generated with [Claude Code](https://claude.com/claude-code)",
        "Co-Authored-By: Qwen Code <noreply@qwen.ai>",
        "Co-authored-by: Grok <noreply@x.ai>",
        "Co-authored-by: Qwen3-Coder <bot@example.com>",
    ],
)
def test_agent_attribution_is_rejected(line: str) -> None:
    assert commits.problems(commit(f"Add a check\n\n{line}")) == [
        "credits an agent as an author: commits-and-review.md forbids it"
    ]


def test_person_as_co_author_is_allowed() -> None:
    message = "Add a check\n\nCo-Authored-By: Dana Smith <dana@example.com>"
    assert commits.problems(commit(message)) == []


def test_agent_name_in_the_body_text_is_allowed() -> None:
    assert commits.problems(commit("Add a hook\n\nThe hook stops Claude Code from pushing.")) == []


def git(repo: Path, *args: str) -> str:
    return subprocess.run(
        ["git", "-C", str(repo), *args], capture_output=True, text=True, check=True
    ).stdout.strip()


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    git(tmp_path, "init", "-q", "-b", "main")
    git(tmp_path, "config", "user.name", "Test")
    git(tmp_path, "config", "user.email", "test@example.com")
    git(tmp_path, "config", "commit.gpgsign", "false")
    no_hooks = tmp_path / ".git" / "no-hooks"
    no_hooks.mkdir()
    git(tmp_path, "config", "core.hooksPath", str(no_hooks))
    git(tmp_path, "commit", "-q", "--allow-empty", "-m", "Start")
    return tmp_path


def test_range_is_read_from_git_with_bodies_and_merges(
    repo: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    git(repo, "checkout", "-q", "-b", "side")
    git(repo, "commit", "-q", "--allow-empty", "-m", "Add a check", "-m", "Body line.")
    git(repo, "checkout", "-q", "main")
    git(repo, "commit", "-q", "--allow-empty", "-m", "Move main on")
    git(repo, "checkout", "-q", "side")
    git(repo, "merge", "-q", "--no-edit", "main")
    monkeypatch.chdir(repo)

    found = commits.read_commits("main..side")

    assert [(c.subject, c.parent_count) for c in found] == [
        ("Merge branch 'main' into side", 2),
        ("Add a check", 1),
    ]
    assert found[1].message == "Add a check\n\nBody line."


def test_main_fails_on_a_bad_commit_and_passes_on_good_ones(
    repo: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    monkeypatch.chdir(repo)
    monkeypatch.delenv("GITHUB_ACTIONS", raising=False)
    git(repo, "commit", "-q", "--allow-empty", "-m", "Add a check")
    assert commits.main(["HEAD~1..HEAD"]) == 0
    git(repo, "commit", "-q", "--allow-empty", "-m", "add a check.")
    assert commits.main(["HEAD~1..HEAD"]) == 1
    out = capsys.readouterr().out
    assert "'add a check.' has a subject that does not start with a capital letter" in out
    assert "::error::" not in out


def test_main_annotates_in_github_actions(
    repo: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    monkeypatch.chdir(repo)
    monkeypatch.setenv("GITHUB_ACTIONS", "true")
    git(repo, "commit", "-q", "--allow-empty", "-m", "add a check")
    assert commits.main(["HEAD~1..HEAD"]) == 1
    assert capsys.readouterr().out.startswith("::error::")


def test_main_reports_a_bad_range(repo: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.chdir(repo)
    assert commits.main(["nosuchref..HEAD"]) == 2


EDITOR_TEMPLATE = (
    "\n# Please enter the commit message for your changes. Lines starting\n"
    "# with '#' will be ignored, and an empty message aborts the commit.\n"
    "# Generated with Claude Code\n"
    "# ------------------------ >8 ------------------------\n"
    "# Do not modify or remove the line above.\n"
    "diff --git a/notes.md b/notes.md\n"
    "+Generated with Claude Code\n"
)


def write_message(repo: Path, text: str) -> str:
    path = repo / ".git" / "COMMIT_EDITMSG"
    path.write_text(text, encoding="utf-8")
    return str(path)


def test_message_file_passes_a_good_message_with_git_comments_and_diff(
    repo: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    monkeypatch.chdir(repo)
    path = write_message(repo, "Add a check\n\nIt blocks a merge.\n" + EDITOR_TEMPLATE)
    assert commits.main(["--message-file", path]) == 0
    assert "no problems" in capsys.readouterr().out


def test_message_file_fails_a_long_subject_and_names_it(
    repo: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    monkeypatch.chdir(repo)
    monkeypatch.delenv("GITHUB_ACTIONS", raising=False)
    path = write_message(repo, "A" * 51 + "\n" + EDITOR_TEMPLATE)
    assert commits.main(["--message-file", path]) == 1
    assert "has a subject of 51 characters, over 50" in capsys.readouterr().out


def test_message_file_fails_agent_credit(repo: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.chdir(repo)
    path = write_message(repo, "Add a check\n\nCo-Authored-By: Qwen Code <noreply@qwen.ai>\n")
    assert commits.main(["--message-file", path]) == 1


def test_message_file_fails_while_a_merge_is_in_progress(
    repo: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.chdir(repo)
    (repo / ".git" / "MERGE_HEAD").write_text(git(repo, "rev-parse", "HEAD") + "\n")
    path = write_message(repo, "Merge branch 'main'\n")
    assert commits.main(["--message-file", path]) == 1


@pytest.mark.parametrize("prefix", ["fixup!", "squash!", "amend!"])
def test_message_file_allows_a_local_autosquash_commit_of_a_long_subject(
    repo: Path, monkeypatch: pytest.MonkeyPatch, prefix: str
) -> None:
    monkeypatch.chdir(repo)
    path = write_message(repo, f"{prefix} {'A' * 50}\n")
    assert commits.main(["--message-file", path]) == 0


def test_message_file_still_fails_agent_credit_on_an_autosquash_commit(
    repo: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.chdir(repo)
    path = write_message(
        repo, "fixup! Add a check\n\nCo-Authored-By: Claude <noreply@anthropic.com>\n"
    )
    assert commits.main(["--message-file", path]) == 1


def test_range_and_message_file_cannot_be_combined(
    repo: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.chdir(repo)
    path = write_message(repo, "Add a check\n")
    with pytest.raises(SystemExit):
        commits.main(["HEAD~1..HEAD", "--message-file", path])
