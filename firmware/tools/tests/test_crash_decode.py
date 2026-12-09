import importlib.util
import pathlib
import struct
import sys
import zlib
from types import ModuleType

import pytest

TOOLS = pathlib.Path(__file__).resolve().parents[1]
FIXTURE = TOOLS / "tests" / "fixtures" / "crash_fixture.elf"
FIXTURE_BUILD_ID = "0131cfbf3653dfd6513819242a211dfb5996db0c"
LEAF_ADDRESS = 0x1004
CALLER_ADDRESS = 0x1020


def load() -> ModuleType:
    spec = importlib.util.spec_from_file_location("crash_decode", TOOLS / "crash_decode.py")
    assert spec is not None
    assert spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules["crash_decode"] = module
    spec.loader.exec_module(module)
    return module


cd = load()


def golden() -> bytes:
    return bytes.fromhex(cd.GOLDEN_HEX)


def seal(body: bytes) -> bytes:
    return body + struct.pack("<I", zlib.crc32(body))


def test_decode_golden_dump() -> None:
    layout = cd.load_layout()
    dump = cd.parse_dump(f"uart:~$ hs crash dump\ncrash {cd.GOLDEN_HEX}\nfailure none\nuart:~$ ")
    assert dump["failure"] is None
    report = cd.decode(layout, dump["crash"])
    assert layout.kinds[report["kind"]] == "FATAL_ERROR"
    assert report["pc"] == 0x0000A4F3
    assert report["lr"] == 0x0000A501
    assert report["sp"] == 0x20001000
    assert report["uptime_s"] == 0x01020304
    assert report["err"] == -5
    assert cd.text_of(report["git_version"]) == "v1.0-3-gabc"
    assert report["build_id"] == bytes(range(20))
    assert report["stack"] == bytes(range(0xA0, 0xE0))
    assert report["log"] == b"ab\n"


def test_decode_rejects_bad_crc() -> None:
    layout = cd.load_layout()
    data = bytearray(golden())
    data[-1] ^= 0x01
    with pytest.raises(cd.DecodeError, match="CRC"):
        cd.decode(layout, bytes(data))
    with pytest.raises(cd.DecodeError, match="bytes"):
        cd.decode(layout, golden()[:-5])
    version_two = bytearray(golden()[:-4])
    version_two[0] = 2
    with pytest.raises(cd.DecodeError, match="version"):
        cd.decode(layout, seal(bytes(version_two)))
    kind_none = bytearray(golden()[:-4])
    kind_none[1] = 0
    with pytest.raises(cd.DecodeError, match="kind"):
        cd.decode(layout, seal(bytes(kind_none)))


def test_fields_come_from_the_header(tmp_path: pathlib.Path) -> None:
    header = tmp_path / "crash_report.h"
    header.write_text(
        cd.REPORT_HEADER.read_text().replace(
            "X(uptime_s, u32, 1)", "X(uptime_s, u32, 1) \\\n    X(extra_mv, u16, 1)"
        )
    )
    layout = cd.load_layout(header)
    names = [f.name for f in layout.fields]
    assert names[names.index("uptime_s") + 1] == "extra_mv"
    assert layout.fixed_size == cd.load_layout().fixed_size + 2
    assert layout.kinds[6] == "INIT_FAIL"
    assert layout.steps[2] == "RECORD"


def test_address_resolves_to_function_and_line() -> None:
    resolver = cd.Resolver(FIXTURE)
    try:
        assert resolver.build_id == FIXTURE_BUILD_ID
        leaf = resolver.locate(LEAF_ADDRESS | 1)
        assert (leaf.function, pathlib.PurePosixPath(leaf.file).name, leaf.line) == (
            "fixture_leaf",
            "crash_fixture.c",
            6,
        )
        caller = resolver.locate(CALLER_ADDRESS)
        assert (caller.function, caller.line) == ("fixture_caller", 11)
        assert resolver.in_text(CALLER_ADDRESS | 1)
        assert not resolver.in_text(0x20001000)
    finally:
        resolver.close()


def test_report_shows_the_call_chain() -> None:
    layout = cd.load_layout()
    report = cd.decode(layout, golden())
    report["pc"] = LEAF_ADDRESS | 1
    report["lr"] = CALLER_ADDRESS | 1
    report["stack"] = struct.pack("<4I", 0x20001000, CALLER_ADDRESS | 1, 0, 0x12345678) + bytes(48)
    report["build_id"] = bytes.fromhex(FIXTURE_BUILD_ID)
    resolver = cd.Resolver(FIXTURE)
    try:
        text = cd.format_report(layout, "crash", report, resolver)
    finally:
        resolver.close()
    assert "pc 0x00001005  fixture_leaf at" in text
    assert "crash_fixture.c:6" in text
    assert "stack: 1 words point into code" in text
    assert "sp+04 0x00001021  fixture_caller at" in text
    assert "WARNING" not in text


def test_archive_names_the_copy_by_build_id(tmp_path: pathlib.Path) -> None:
    target = cd.archive(FIXTURE, tmp_path)
    assert target == tmp_path / f"{FIXTURE_BUILD_ID}.elf"
    assert target.read_bytes() == FIXTURE.read_bytes()


def test_arm_fault_reason_and_docker_path_are_readable() -> None:
    layout = cd.load_layout()
    report = cd.decode(layout, golden())
    report["fatal_reason"] = 25
    text = cd.format_report(layout, "crash", report, None)
    assert "reason 25 (K_ERR_ARM_BUS_PRECISE_DATA_BUS)" in text
    assert str(cd.Location("cmd_test", "/src/firmware/src/crash/crash.c", 512)) == (
        "cmd_test at firmware/src/crash/crash.c:512"
    )


def test_cut_dump_line_is_a_decode_error_not_a_crash() -> None:
    layout = cd.load_layout()
    dump = cd.parse_dump(f"crash {cd.GOLDEN_HEX[:219]}\nfailure none\n")
    assert dump["crash"] == b""
    with pytest.raises(cd.DecodeError, match="0 bytes"):
        cd.decode(layout, dump["crash"])
