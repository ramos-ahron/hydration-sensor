from pathlib import Path

import pytest

from docs.assets.operations.scripts import crash_time


class FakePort:
    def __init__(self) -> None:
        self.written: list[str] = []

    @property
    def in_waiting(self) -> int:
        return 3

    def write(self, data: bytes, /) -> int:
        self.written.append(data.decode().strip())
        return len(data)

    def read(self, size: int, /) -> bytes:
        return b"ok\n"[:size]


@pytest.fixture
def console(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> tuple[crash_time.Console, FakePort]:
    monkeypatch.setattr("time.sleep", lambda _s: None)
    monkeypatch.setattr("subprocess.run", lambda *_a, **_k: None)
    port = FakePort()
    return crash_time.Console(port, tmp_path / "console.txt", "1050221418"), port


def test_one_run_sends_the_shell_commands_in_order(
    console: tuple[crash_time.Console, FakePort],
) -> None:
    crash_time.run_cases(console[0], runs=1)
    assert console[1].written == [
        "hs crash clear",
        "hs crash test panic",
        "hs crash test panic",
        "hs crash clear",
        "hs store fault 1",
        "hs press short",
        "hs store fault 0",
        "hs crash show",
        "hs crash clear",
    ]


def test_each_case_is_marked_in_the_capture(
    console: tuple[crash_time.Console, FakePort], tmp_path: Path
) -> None:
    crash_time.run_cases(console[0], runs=2)
    text = (tmp_path / "console.txt").read_text(encoding="utf-8")
    headings = [line for line in text.splitlines() if line.startswith("=== ")]
    assert headings == [
        "=== A pin reset, nothing waiting 0",
        "=== A pin reset, nothing waiting 1",
        "=== B crash waiting, nothing stored 0",
        "=== B crash waiting, nothing stored 1",
        "=== C crash waiting, report stored 0",
        "=== C crash waiting, report stored 1",
        "=== D WRITE_ERROR failure report 0",
        "=== D WRITE_ERROR failure report 1",
    ]


def test_pin_reset_uses_the_dk_serial(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    calls: list[list[str]] = []
    monkeypatch.setattr("time.sleep", lambda _s: None)
    monkeypatch.setattr("subprocess.run", lambda cmd, **_k: calls.append(cmd))
    port = FakePort()
    crash_time.Console(port, tmp_path / "c.txt", "42").reset_pin()
    assert calls == [["nrfjprog", "--pinreset", "-s", "42"]]
