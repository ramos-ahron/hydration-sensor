import json
import os
import re
import subprocess
import sys
from pathlib import Path

import pytest

from ci.tools import verify
from ci.tools.verify import Result, Suite

TOOLCHAIN_INDEX = [
    {
        "toolchains": [
            {"identifier": {"bundle_id": "aaa"}, "ncs_versions": ["v3.1.0"]},
            {"identifier": {"bundle_id": "bbb"}, "ncs_versions": ["v3.2.4", "v3.2.3"]},
        ]
    }
]


def write_index(root: Path) -> None:
    (root / "toolchains").mkdir()
    (root / "toolchains" / "toolchains.json").write_text(json.dumps(TOOLCHAIN_INDEX))


def test_toolchain_is_the_bundle_listed_for_the_ncs_version(tmp_path: Path) -> None:
    write_index(tmp_path)
    assert verify.find_toolchain(tmp_path, "v3.2.4") == tmp_path / "toolchains" / "bbb"
    assert verify.find_toolchain(tmp_path, "v3.1.0") == tmp_path / "toolchains" / "aaa"


def test_no_toolchain_for_an_unknown_version_or_without_an_index(tmp_path: Path) -> None:
    write_index(tmp_path)
    assert verify.find_toolchain(tmp_path, "v9.9.9") is None
    assert verify.find_toolchain(tmp_path / "none", "v3.2.4") is None
    assert verify.find_toolchain(tmp_path, None) is None


def test_locked_clang_format_is_the_version_in_uv_lock() -> None:
    lock = (Path(__file__).resolve().parents[2] / "uv.lock").read_text(encoding="utf-8")
    locked = re.search(r'name = "clang-format"\nversion = "([^"]+)"', lock)
    assert locked, "uv.lock has no clang-format package"
    tool = verify.locked_clang_format()
    assert tool, "clang-format is not installed next to the running Python"
    version = subprocess.run([tool, "--version"], capture_output=True, text=True).stdout
    assert f"version {locked.group(1)}" in version, (tool, version)


def test_pinned_value_is_read_from_the_workflow(tmp_path: Path) -> None:
    yml = tmp_path / "build.yml"
    yml.write_text("env:\n  NCS_VERSION: v3.2.4\n  BOARD: x\n")
    assert verify.pinned_value(yml, r"NCS_VERSION:\s*(\S+)") == "v3.2.4"
    assert verify.pinned_value(yml, r"clang-format==([\d.]+)") is None
    assert verify.pinned_value(tmp_path / "none.yml", r"NCS_VERSION:\s*(\S+)") is None


def test_toolchain_env_sets_strings_and_prepends_paths(tmp_path: Path) -> None:
    doc = {
        "env_vars": [
            {"key": "ZEPHYR_TOOLCHAIN_VARIANT", "type": "string", "value": "zephyr"},
            {
                "key": "PATH",
                "type": "relative_paths",
                "values": ["bin", "opt/bin"],
                "existing_value_treatment": "prepend_to",
            },
            {"key": "PYTHONPATH", "type": "relative_paths", "values": ["opt/lib"]},
        ]
    }
    (tmp_path / "environment.json").write_text(json.dumps(doc))
    env = verify.toolchain_env(tmp_path, {"PATH": "old", "PYTHONPATH": "user"})
    assert env["ZEPHYR_TOOLCHAIN_VARIANT"] == "zephyr"
    assert env["PATH"] == os.pathsep.join([str(tmp_path / "bin"), str(tmp_path / "opt/bin"), "old"])
    assert env["PYTHONPATH"] == str(tmp_path / "opt/lib")


def test_toolchain_env_leaves_the_base_env_unchanged(tmp_path: Path) -> None:
    (tmp_path / "environment.json").write_text(
        json.dumps({"env_vars": [{"key": "A", "type": "string", "value": "1"}]})
    )
    base = {"PATH": "old"}
    verify.toolchain_env(tmp_path, base)
    assert base == {"PATH": "old"}


def write_twister(out: Path, suites: list[dict[str, object]]) -> None:
    out.mkdir()
    (out / "twister.json").write_text(json.dumps({"testsuites": suites}))


def test_twister_results_count_passed_cases_per_suite(tmp_path: Path) -> None:
    write_twister(
        tmp_path / "t",
        [
            {
                "name": "firmware/tests/record/hs.record",
                "status": "passed",
                "testcases": [{"status": "passed"}, {"status": "passed"}],
            },
            {
                "name": "firmware/tests/uplink/hs.uplink",
                "status": "failed",
                "reason": "Flash error",
                "testcases": [{"status": "passed"}, {"status": "failed"}],
            },
        ],
    )
    assert verify.read_twister(tmp_path / "t") == [
        Suite("hs.record", "passed", "", 2, 2),
        Suite("hs.uplink", "failed", "Flash error", 1, 2),
    ]


def test_no_twister_json_is_no_result(tmp_path: Path) -> None:
    assert verify.read_twister(tmp_path) is None


def test_build_only_accepts_built_and_not_run() -> None:
    suites = [
        Suite("a", "built", "", 0, 3),
        Suite("b", "not run", "", 0, 1),
        Suite("c", "filtered", "", 0, 0),
        Suite("d", "error", "build failed", 0, 2),
    ]
    assert [s.name for s in verify.bad_suites(suites, only_build=True)] == ["d"]
    assert [s.name for s in verify.bad_suites(suites, only_build=False)] == ["a", "b", "d"]


@pytest.mark.parametrize(
    "reason",
    [
        "Timeout during flashing",
        "Flash Error",
        "Device issue (Flash error?)",
        "Device issue (Flash error)",
    ],
)
def test_retry_for_each_twister_flash_failure_reason(reason: str) -> None:
    assert verify.flash_timeouts_only([Suite("a", "failed", reason, 0, 1)])


def test_no_retry_when_any_failure_is_not_a_flash_failure() -> None:
    flash_error = Suite("a", "failed", "Flash Error", 0, 1)
    assertion = Suite("b", "failed", "Testsuite failed", 0, 1)
    assert not verify.flash_timeouts_only([flash_error, assertion])
    assert not verify.flash_timeouts_only([])


def test_scenarios_split_on_commas() -> None:
    assert verify.split_scenarios(["hs.record,hs.uplink", "hs.fsm"]) == [
        "hs.record",
        "hs.uplink",
        "hs.fsm",
    ]


def test_arguments_after_double_dash_go_to_the_app_build() -> None:
    opts = verify.parse_args(["--no-tests", "--", "-DEXTRA_CONF_FILE=prj_bench.conf"])
    assert opts.no_tests
    assert opts.app_args == ["-DEXTRA_CONF_FILE=prj_bench.conf"]


def test_summary_table_escapes_pipes_and_newlines() -> None:
    results = [
        Result("copy", "PASS", "a -> b", 1.4),
        Result("format", "FAIL", "x | y\nz", 2.6),
    ]
    md = verify.summary_markdown(results, "fw at abc123")
    assert md.splitlines()[0] == "# verify.sh: FAIL"
    assert "| copy | PASS | 1 | a -> b |" in md
    assert "| format | FAIL | 3 | x \\| y<br>z |" in md


def test_summary_passes_when_nothing_failed() -> None:
    md = verify.summary_markdown([Result("copy", "PASS", "", 0)], "fw")
    assert md.startswith("# verify.sh: PASS\n")


def test_flash_failure_headline_is_the_flash_error() -> None:
    out = [
        "Archived x.elf",
        "error: No nRF52840 DK found by nrfutil. Connect the DK, or set HS_DK_SERIAL.",
    ]
    assert verify.flash_failure(out, 1) == (
        "ci/flash.sh: No nRF52840 DK found by nrfutil. Connect the DK, or set HS_DK_SERIAL."
    )


def test_flash_failure_headline_is_the_last_error() -> None:
    out = ["error: first", "Flashing the device image", "error: nrfutil device reset failed"]
    assert verify.flash_failure(out, 1) == "ci/flash.sh: nrfutil device reset failed"


def test_flash_failure_without_an_error_line_gives_the_exit_code() -> None:
    assert verify.flash_failure(["Traceback (most recent call last):"], 2) == "ci/flash.sh: exit 2"
    assert verify.flash_failure([], 1) == "ci/flash.sh: exit 1"


def test_mirror_replaces_the_copy_without_build_folders(tmp_path: Path) -> None:
    src = tmp_path / "src"
    (src / "tests" / "build").mkdir(parents=True)
    (src / "tests" / "build" / "x.o").write_text("o")
    (src / "tests" / "a.c").write_text("a")
    dest = tmp_path / "dest"
    dest.mkdir()
    (dest / "stale.c").write_text("old")
    verify.mirror(src, dest)
    assert (dest / "tests" / "a.c").read_text() == "a"
    assert not (dest / "tests" / "build").exists()
    assert not (dest / "stale.c").exists()


def test_watched_command_that_prints_nothing_is_stopped(tmp_path: Path) -> None:
    code = verify.run_watched(
        [sys.executable, "-c", "import time; time.sleep(60)"],
        tmp_path / "log",
        tmp_path,
        dict(os.environ),
        silence_minutes=0,
        poll_seconds=0.2,
    )
    assert code is None


def test_watched_command_returns_its_exit_code(tmp_path: Path) -> None:
    log = tmp_path / "log"
    code = verify.run_watched(
        [sys.executable, "-c", "print('hi'); raise SystemExit(3)"],
        log,
        tmp_path,
        dict(os.environ),
        silence_minutes=1,
    )
    assert code == 3
    assert log.read_text().strip() == "hi"


def test_tail_keeps_non_ascii_log_text(tmp_path: Path) -> None:
    log = tmp_path / "log"
    log.write_bytes("first\n\u2550\u2550 done\n".encode())
    assert verify.tail(log, 1) == "\u2550\u2550 done"


def test_second_run_in_the_same_work_folder_is_refused(tmp_path: Path) -> None:
    refused = pytest.raises(verify.VerifyError, match="Another verify")
    with verify.work_lock(tmp_path), refused, verify.work_lock(tmp_path):
        pass


def test_work_folder_is_free_again_after_a_run(tmp_path: Path) -> None:
    with verify.work_lock(tmp_path):
        pass
    with verify.work_lock(tmp_path):
        pass
