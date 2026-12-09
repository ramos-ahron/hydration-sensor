import argparse
import dataclasses
import datetime
import os
import pathlib
import re
import shutil
import struct
import sys
import tempfile
import time
import zlib
from collections.abc import Iterable, Sequence
from typing import Any

TOOLS_DIR = pathlib.Path(__file__).resolve().parent
FIRMWARE_DIR = TOOLS_DIR.parent
REPORT_HEADER = FIRMWARE_DIR / "src/crash/crash_report.h"
ARCHIVE_DIR = FIRMWARE_DIR / "build-archive"
DUMP_DIR = ARCHIVE_DIR / "dumps"

JLINK_VID = 0x1366
SHELL_BAUD = 115200
SERIAL_TIMEOUT_S = 0.2
DUMP_WAIT_S = 5.0
CRC_SIZE = 4
THUMB_BIT = 1
WORD = 4
SLOTS = ("crash", "failure")

WIRE = {"u8": ("B", 1), "u16": ("H", 2), "i16": ("h", 2), "u32": ("I", 4)}

K_ERR_ARCH_START = 16
K_ERR_ARM_CORTEX_M = (
    "MEM_GENERIC",
    "MEM_STACKING",
    "MEM_UNSTACKING",
    "MEM_DATA_ACCESS",
    "MEM_INSTRUCTION_ACCESS",
    "MEM_FP_LAZY_STATE_PRESERVATION",
    "BUS_GENERIC",
    "BUS_STACKING",
    "BUS_UNSTACKING",
    "BUS_PRECISE_DATA_BUS",
    "BUS_IMPRECISE_DATA_BUS",
    "BUS_INSTRUCTION_BUS",
    "BUS_FP_LAZY_STATE_PRESERVATION",
    "USAGE_GENERIC",
    "USAGE_DIV_0",
    "USAGE_UNALIGNED_ACCESS",
    "USAGE_STACK_OVERFLOW",
    "USAGE_NO_COPROCESSOR",
    "USAGE_ILLEGAL_EXC_RETURN",
    "USAGE_ILLEGAL_EPSR",
    "USAGE_UNDEFINED_INSTRUCTION",
)
FATAL_REASONS = {
    0: "CPU exception",
    1: "Unhandled interrupt",
    2: "Stack overflow",
    3: "Kernel oops",
    4: "Kernel panic",
    **{K_ERR_ARCH_START + i: f"K_ERR_ARM_{name}" for i, name in enumerate(K_ERR_ARM_CORTEX_M)},
}
DOCKER_SOURCE_PREFIX = "/src/"

FIELD_ROW = re.compile(r"^\s*X\((\w+),\s*(\w+),\s*(\d+)\)\s*\\?\s*$")
ENUM_ROW = re.compile(r"^\s*(CRASH_(KIND|INIT_STEP)_(\w+))\s*=\s*(\d+),")
DUMP_ROW = re.compile(r"\b(crash|failure) ([0-9a-f]+|none|error -?\d+)\s*$")
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

GOLDEN_HEX = (
    "01010201020400fbff04030201f3a4000001a500000000006100100020000102030405060708090a0b0c"
    "0d0e0f1011121376312e302d332d67616263000000000000000000000000000000000000000000706970"
    "656c696e650000000000000000a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbc"
    "bdbebfc0c1c2c3c4c5c6c7c8c9cacbcccdcecfd0d1d2d3d4d5d6d7d8d9dadbdcdddedf030061620a3b80"
    "1a2d"
)


class DecodeError(ValueError):
    pass


@dataclasses.dataclass(frozen=True)
class Field:
    name: str
    wire_type: str
    count: int

    @property
    def size(self) -> int:
        return self.count if self.wire_type == "bytes" else WIRE[self.wire_type][1]


@dataclasses.dataclass(frozen=True)
class Layout:
    version: int
    log_len: int
    crc_init: int
    fields: tuple[Field, ...]
    kinds: dict[int, str]
    steps: dict[int, str]

    @property
    def fixed_size(self) -> int:
        return sum(f.size for f in self.fields)


@dataclasses.dataclass(frozen=True)
class Location:
    function: str
    file: str
    line: int

    def __str__(self) -> str:
        file = self.file.removeprefix(DOCKER_SOURCE_PREFIX)
        where = f"{file}:{self.line}" if file else "?"
        return f"{self.function} at {where}"


def load_layout(path: pathlib.Path = REPORT_HEADER) -> Layout:
    text = path.read_text()
    version = re.search(r"#define CRASH_REPORT_VERSION\s+(\d+)", text)
    log_len = re.search(r"#define CRASH_REPORT_LOG_LEN\s+(\d+)", text)
    crc_init = re.search(r"#define CRASH_REPORT_CRC_INIT\s+(0x[0-9A-Fa-f]+)u?\b", text)
    fields: list[Field] = []
    kinds: dict[int, str] = {}
    steps: dict[int, str] = {}
    for line in text.splitlines():
        row = FIELD_ROW.match(line)
        if row:
            name, wire_type, count = row.groups()
            if wire_type != "bytes" and wire_type not in WIRE:
                raise SystemExit(f"unknown wire type {wire_type} in {path}")
            fields.append(Field(name, wire_type, int(count)))
            continue
        enum = ENUM_ROW.match(line)
        if enum:
            _, group, name, value = enum.groups()
            (kinds if group == "KIND" else steps)[int(value)] = name
    if not (version and log_len and crc_init and fields and kinds and steps):
        raise SystemExit(f"cannot parse the report layout from {path}")
    if fields[-1].name != "log_len":
        raise SystemExit(f"the last field in {path} is {fields[-1].name}, want log_len")
    return Layout(
        int(version.group(1)),
        int(log_len.group(1)),
        int(crc_init.group(1), 16),
        tuple(fields),
        kinds,
        steps,
    )


def crc32(data: bytes, seed: int) -> int:
    return zlib.crc32(data, seed) & 0xFFFFFFFF


def decode(layout: Layout, data: bytes) -> dict[str, Any]:
    minimum = layout.fixed_size + CRC_SIZE
    if len(data) < minimum or len(data) > minimum + layout.log_len:
        raise DecodeError(f"{len(data)} bytes, want {minimum} to {minimum + layout.log_len}")
    report: dict[str, Any] = {}
    offset = 0
    for field in layout.fields:
        raw = data[offset : offset + field.size]
        if field.wire_type == "bytes":
            report[field.name] = raw
        else:
            report[field.name] = struct.unpack("<" + WIRE[field.wire_type][0], raw)[0]
        offset += field.size
    if len(data) != minimum + report["log_len"]:
        raise DecodeError(
            f"{len(data)} bytes, but log_len {report['log_len']} wants "
            f"{minimum + report['log_len']}"
        )
    want_crc = struct.unpack("<I", data[-CRC_SIZE:])[0]
    if crc32(data[:-CRC_SIZE], layout.crc_init) != want_crc:
        raise DecodeError("CRC mismatch")
    if report["version"] != layout.version:
        raise DecodeError(f"version {report['version']}, want {layout.version}")
    if report["kind"] not in layout.kinds or layout.kinds[report["kind"]] == "NONE":
        raise DecodeError(f"unknown kind {report['kind']}")
    report["log"] = data[offset : offset + report["log_len"]]
    return report


def text_of(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


def parse_dump(text: str) -> dict[str, bytes | None]:
    found: dict[str, bytes | None] = {}
    for line in ANSI.sub("", text).splitlines():
        row = DUMP_ROW.search(line.strip())
        if not row:
            continue
        slot, value = row.groups()
        if not re.fullmatch(r"[0-9a-f]+", value):
            found[slot] = None
            continue
        try:
            found[slot] = bytes.fromhex(value)
        except ValueError:
            found[slot] = b""
    return found


def build_id_of(elf: Any) -> str | None:
    for section in elf.iter_sections():
        if section.header.sh_type != "SHT_NOTE":
            continue
        for note in section.iter_notes():
            if note["n_type"] == "NT_GNU_BUILD_ID":
                return str(note["n_desc"])
    return None


class Resolver:
    def __init__(self, path: pathlib.Path) -> None:
        from elftools.elf.elffile import ELFFile

        self._file = path.open("rb")
        self.elf = ELFFile(self._file)
        self.build_id = build_id_of(self.elf)
        self._functions = self._load_functions()
        self._text = self._text_range()
        self._lines = self._load_lines()

    def close(self) -> None:
        self._file.close()

    def _load_functions(self) -> list[tuple[int, int, str]]:
        from elftools.elf.sections import SymbolTableSection

        table = self.elf.get_section_by_name(".symtab")
        if not isinstance(table, SymbolTableSection):
            return []
        functions = []
        for symbol in table.iter_symbols():
            if symbol["st_info"]["type"] == "STT_FUNC" and symbol["st_size"] > 0:
                start = symbol["st_value"] & ~THUMB_BIT
                functions.append((start, start + symbol["st_size"], symbol.name))
        return sorted(functions)

    def _text_range(self) -> tuple[int, int]:
        text = self.elf.get_section_by_name("text") or self.elf.get_section_by_name(".text")
        if text is None:
            return (0, 0)
        return (text["sh_addr"], text["sh_addr"] + text["sh_size"])

    def _load_lines(self) -> list[tuple[int, int, str, int]]:
        if not self.elf.has_dwarf_info():
            return []
        dwarf = self.elf.get_dwarf_info()
        spans = []
        for unit in dwarf.iter_CUs():
            program = dwarf.line_program_for_CU(unit)
            if program is None:
                continue
            files = program["file_entry"]
            dirs = program["include_directory"]
            base = 0 if program.header["version"] >= 5 else 1
            previous = None
            for entry in program.get_entries():
                state = entry.state
                if state is None:
                    continue
                if previous is not None and state.address > previous.address:
                    spans.append(
                        (
                            previous.address,
                            state.address,
                            file_name(files, dirs, previous.file - base, base),
                            previous.line,
                        )
                    )
                previous = None if state.end_sequence else state
        return sorted(spans)

    def in_text(self, address: int) -> bool:
        return self._text[0] <= (address & ~THUMB_BIT) < self._text[1]

    def locate(self, address: int) -> Location:
        address &= ~THUMB_BIT
        function = "?"
        for start, end, name in self._functions:
            if start <= address < end:
                function = name
                break
        for start, end, file, line in self._lines:
            if start <= address < end:
                return Location(function, file, line)
        return Location(function, "", 0)


def file_name(files: Sequence[Any], dirs: Sequence[bytes], index: int, base: int) -> str:
    if not 0 <= index < len(files):
        return "?"
    entry = files[index]
    name = str(entry.name.decode(errors="replace"))
    folder = int(entry.dir_index) - base
    if 0 <= folder < len(dirs):
        return str(pathlib.PurePosixPath(dirs[folder].decode(errors="replace")) / name)
    return name


def stack_words(stack: bytes) -> Iterable[tuple[int, int]]:
    for offset in range(0, len(stack) - WORD + 1, WORD):
        yield offset, struct.unpack_from("<I", stack, offset)[0]


def format_report(
    layout: Layout, slot: str, report: dict[str, Any], resolver: Resolver | None
) -> str:
    kind = layout.kinds.get(report["kind"], str(report["kind"]))
    build_id = report["build_id"].hex()
    lines = [f"{slot}: {kind}"]
    if slot == "crash":
        latest = layout.kinds.get(report["latest_kind"], str(report["latest_kind"]))
        lines.append(f"  later crashes {report['later_crashes']}, latest {latest}")
    if report["uptime_s"] != 0:
        lines.append(f"  uptime {report['uptime_s']} s")
    lines.append(f"  git {text_of(report['git_version'])}")
    lines.append(f"  build id {build_id}")
    if resolver is not None and resolver.build_id not in (None, build_id):
        lines.append(
            f"  WARNING: the ELF has build id {resolver.build_id}, so the lines below "
            "may point to the wrong code"
        )
    if kind == "FATAL_ERROR":
        reason = FATAL_REASONS.get(report["fatal_reason"], "unknown")
        lines.append(
            f"  reason {report['fatal_reason']} ({reason}), thread {text_of(report['thread'])}"
        )
        for name in ("pc", "lr"):
            where = f"  {resolver.locate(report[name])}" if resolver else ""
            lines.append(f"  {name} 0x{report[name]:08x}{where}")
        lines.append(f"  xpsr 0x{report['xpsr']:08x} sp 0x{report['sp']:08x}")
        if resolver is not None:
            calls = [(o, w) for o, w in stack_words(report["stack"]) if resolver.in_text(w)]
            lines.append(f"  stack: {len(calls)} words point into code")
            lines.extend(f"    sp+{o:02d} 0x{w:08x}  {resolver.locate(w)}" for o, w in calls)
        else:
            lines.append(f"  stack {report['stack'].hex()}")
    if slot == "failure":
        step = layout.steps.get(report["init_step"], str(report["init_step"]))
        lines.append(f"  init step {step}, err {report['err']}")
    log = report["log"].decode("utf-8", "replace")
    lines.append(f"  log ({report['log_len']} bytes):")
    lines.extend("    " + line for line in log.splitlines())
    return "\n".join(lines)


def find_elf(build_id: str, elf: pathlib.Path | None) -> pathlib.Path | None:
    if elf is not None:
        return elf
    candidate = ARCHIVE_DIR / f"{build_id}.elf"
    return candidate if candidate.exists() else None


def archive(elf: pathlib.Path, folder: pathlib.Path = ARCHIVE_DIR) -> pathlib.Path:
    resolver = Resolver(elf)
    build_id = resolver.build_id
    resolver.close()
    if build_id is None:
        raise SystemExit(f"{elf} has no GNU build id")
    folder.mkdir(parents=True, exist_ok=True)
    target = folder / f"{build_id}.elf"
    shutil.copyfile(elf, target)
    return target


def dk_port() -> str:
    from serial.tools import list_ports

    if os.environ.get("HS_DK_PORT"):
        return os.environ["HS_DK_PORT"]
    ports = [
        p.device
        for p in list_ports.comports()
        if p.vid == JLINK_VID and (p.location or "").endswith(".0")
    ]
    if len(ports) != 1:
        raise SystemExit(f"found {len(ports)} J-Link shell ports {ports}; pass --port")
    return str(ports[0])


def shell_command(port: str, command: str, wait_s: float = DUMP_WAIT_S) -> str:
    import serial

    with serial.Serial(port, SHELL_BAUD, timeout=SERIAL_TIMEOUT_S) as link:
        link.reset_input_buffer()
        link.write(b"\r")
        time.sleep(SERIAL_TIMEOUT_S)
        link.reset_input_buffer()
        link.write(command.encode() + b"\r")
        received = bytearray()
        end = time.monotonic() + wait_s
        while time.monotonic() < end:
            chunk = link.read(4096)
            received += chunk
            text = received.decode("utf-8", "replace")
            if command != "hs crash dump" and chunk == b"" and received:
                break
            if all(re.search(rf"\b{slot} [^\r\n]*\n", ANSI.sub("", text)) for slot in SLOTS):
                break
        return received.decode("utf-8", "replace")


def show(layout: Layout, dump: dict[str, bytes | None], elf: pathlib.Path | None) -> int:
    status = 0
    for slot in SLOTS:
        if slot not in dump:
            print(f"{slot}: missing from the dump")
            status = 1
            continue
        data = dump[slot]
        if data is None:
            print(f"{slot}: none")
            continue
        try:
            report = decode(layout, data)
        except DecodeError as err:
            print(f"{slot}: cannot decode ({err})")
            status = 1
            continue
        build_id = report["build_id"].hex()
        path = find_elf(build_id, elf)
        resolver = Resolver(path) if path is not None else None
        if resolver is None:
            print(f"(no ELF for build id {build_id} in {ARCHIVE_DIR}; pass --elf)")
        print(format_report(layout, slot, report, resolver))
        if resolver is not None:
            resolver.close()
    return status


def selftest() -> None:
    layout = load_layout()
    golden = bytes.fromhex(GOLDEN_HEX)
    report = decode(layout, golden)
    assert report["pc"] == 0x0000A4F3, hex(report["pc"])
    assert report["later_crashes"] == 0x0102
    assert report["err"] == -5
    assert report["log"] == b"ab\n"
    assert text_of(report["thread"]) == "pipeline"
    assert layout.kinds[report["kind"]] == "FATAL_ERROR"
    assert layout.kinds[report["latest_kind"]] == "WATCHDOG"
    bad = bytearray(golden)
    bad[-1] ^= 1
    try:
        decode(layout, bytes(bad))
    except DecodeError:
        pass
    else:
        raise AssertionError("a flipped CRC bit decoded")
    dump = parse_dump(f"uart:~$ hs crash dump\r\n\x1b[1;32mcrash {GOLDEN_HEX}\r\nfailure none\r\n")
    assert dump == {"crash": golden, "failure": None}, dump
    with tempfile.TemporaryDirectory() as tmp:
        header = pathlib.Path(tmp) / "crash_report.h"
        header.write_text(
            REPORT_HEADER.read_text().replace(
                "X(log_len, u16, 1)", "X(extra, u8, 1) \\\n    X(log_len, u16, 1)"
            )
        )
        assert load_layout(header).fixed_size == layout.fixed_size + 1
    print("selftest ok")


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Read the Crash report and the Failure report from the DK over the hs shell "
        "(or from a saved dump), decode them, and resolve code addresses with the matching ELF."
    )
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--port", help="the DK shell port; found from the J-Link if left out")
    source.add_argument("--file", type=pathlib.Path, help="a saved 'hs crash dump' output")
    parser.add_argument(
        "--elf",
        type=pathlib.Path,
        help="the zephyr.elf to use instead of build-archive/<build id>.elf",
    )
    parser.add_argument(
        "--clear",
        action="store_true",
        help="save the dump to build-archive/dumps, then run 'hs crash clear'",
    )
    parser.add_argument(
        "--archive",
        type=pathlib.Path,
        metavar="ELF",
        help="copy ELF to build-archive/<build id>.elf and exit",
    )
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv)

    if args.selftest:
        selftest()
        return 0
    if args.archive:
        print(archive(args.archive))
        return 0
    layout = load_layout()
    if args.file:
        text = args.file.read_text(errors="replace")
        port = None
    else:
        port = args.port or dk_port()
        text = shell_command(port, "hs crash dump")
    if args.clear:
        if port is None:
            raise SystemExit("--clear needs the DK, not --file")
        DUMP_DIR.mkdir(parents=True, exist_ok=True)
        stamp = datetime.datetime.now(datetime.UTC).strftime("%Y%m%dT%H%M%SZ")
        saved = DUMP_DIR / f"dump-{stamp}.txt"
        saved.write_text(text)
        print(f"saved {saved}")
    status = show(layout, parse_dump(text), args.elf)
    if args.clear and port is not None:
        shell_command(port, "hs crash clear", SERIAL_TIMEOUT_S * 5)
        print("cleared the reports on the device")
    return status


if __name__ == "__main__":
    sys.exit(main())
