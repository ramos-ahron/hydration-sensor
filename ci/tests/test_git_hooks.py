import os
import shutil
import subprocess
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
CLEAN_C = "int answer(void)\n{\n    return 42;\n}\n"
GOOD_SUBJECT = "Add the answer"


def git(
    repo: Path, *args: str, env: dict[str, str] | None = None
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["git", "-C", str(repo), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        env=env,
    )


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    git(tmp_path, "init", "-q", "-b", "main")
    git(tmp_path, "config", "user.name", "Test")
    git(tmp_path, "config", "user.email", "test@example.com")
    git(tmp_path, "config", "commit.gpgsign", "false")
    git(tmp_path, "config", "core.hooksPath", (REPO / ".githooks").as_posix())
    shutil.copy(REPO / ".clang-format", tmp_path / ".clang-format")
    return tmp_path


def commit(
    repo: Path, c_source: str, message: str, env: dict[str, str] | None = None
) -> subprocess.CompletedProcess[str]:
    (repo / "answer.c").write_text(c_source, encoding="utf-8", newline="\n")
    git(repo, "add", "answer.c", ".clang-format")
    return git(repo, "commit", "-q", "-m", message, env=env)


def test_clean_commit_passes_both_hooks(repo: Path) -> None:
    done = commit(repo, CLEAN_C, GOOD_SUBJECT)
    assert done.returncode == 0, done.stderr
    assert git(repo, "log", "--format=%s").stdout.strip() == GOOD_SUBJECT


def test_formatting_difference_is_rejected_with_the_fix(repo: Path) -> None:
    done = commit(repo, "int answer(void){return 42;}\n", GOOD_SUBJECT)
    assert done.returncode != 0
    assert "uv run clang-format -i" in done.stderr
    assert git(repo, "rev-parse", "-q", "--verify", "HEAD").returncode != 0


def test_new_comment_is_rejected(repo: Path) -> None:
    done = commit(repo, CLEAN_C.replace("return 42;", "return 42; /* why */"), GOOD_SUBJECT)
    assert done.returncode != 0
    assert "comments.md" in done.stderr


def test_subject_over_50_characters_is_rejected_with_the_fix(repo: Path) -> None:
    done = commit(repo, CLEAN_C, "A" * 51)
    assert done.returncode != 0
    assert "has a subject of 51 characters, over 50" in done.stdout + done.stderr
    saved = (repo / ".git" / "COMMIT_EDITMSG").as_posix()
    assert "Run the same git commit again with: -e -F" in done.stderr
    assert saved.lower() in done.stderr.lower()


def test_agent_credit_is_rejected(repo: Path) -> None:
    done = commit(repo, CLEAN_C, GOOD_SUBJECT + "\n\nCo-Authored-By: Qwen Code <noreply@qwen.ai>")
    assert done.returncode != 0
    assert "credits an agent" in done.stdout + done.stderr


def test_hooks_ignore_the_toolchain_python_environment(repo: Path, tmp_path: Path) -> None:
    toolchain = tmp_path / "toolchain-site-packages"
    (toolchain / "clang_format").mkdir(parents=True)
    (toolchain / "clang_format" / "__init__.py").write_text(
        "def clang_format():\n    raise SystemExit('clang-format from PYTHONPATH')\n",
        encoding="utf-8",
    )
    env = {
        **os.environ,
        "PYTHONHOME": str(tmp_path / "no-python-here"),
        "PYTHONPATH": str(toolchain),
    }
    done = commit(repo, CLEAN_C, GOOD_SUBJECT, env=env)
    assert done.returncode == 0, done.stderr


def test_missing_uv_fails_with_the_setup_command(repo: Path) -> None:
    uv_names = {"uv", "uv.exe"}
    path = [
        d
        for d in os.environ["PATH"].split(os.pathsep)
        if not any((Path(d) / name).is_file() for name in uv_names)
    ]
    env = {**os.environ, "PATH": os.pathsep.join(path)}
    done = commit(repo, CLEAN_C, GOOD_SUBJECT, env=env)
    assert done.returncode != 0
    assert "uv is not on PATH" in done.stderr
    assert "uv sync" in done.stderr
