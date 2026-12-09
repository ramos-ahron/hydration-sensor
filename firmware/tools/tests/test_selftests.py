import importlib.util
import sys
from pathlib import Path
from types import ModuleType

import pytest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "firmware" / "tools"))
SCRIPTS = [
    REPO / "firmware" / "tools" / "ble_decode.py",
    REPO / "firmware" / "tools" / "comment_ratchet.py",
    REPO / "firmware" / "tools" / "crash_decode.py",
    REPO / "firmware" / "tools" / "kconfig_refs.py",
    REPO / "firmware" / "tools" / "size_budget.py",
    REPO / ".claude" / "hooks" / "after_edit.py",
    REPO / ".claude" / "hooks" / "guard_bash.py",
]


def load(path: Path) -> ModuleType:
    spec = importlib.util.spec_from_file_location(path.stem, path)
    assert spec is not None
    assert spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.mark.parametrize("script", SCRIPTS, ids=lambda p: p.name)
def test_selftest_passes(script: Path) -> None:
    load(script).selftest()
