import argparse
import json
import re
import struct
import sys
import tempfile
from pathlib import Path
from typing import NamedTuple

BUDGET = Path(__file__).resolve().parents[1] / "size_budget.json"
ROUND_BYTES = 1024
PT_LOAD = 1
ELF_HEADER = struct.Struct("<16sHHIIIIIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIIIIIII")
REGION_ROW = re.compile(r"^(FLASH|RAM)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)", re.MULTILINE)


class Usage(NamedTuple):
    flash_bytes: int
    ram_bytes: int


class Region(NamedTuple):
    origin: int
    length: int

    def holds(self, address: int) -> bool:
        return self.origin <= address < self.origin + self.length


class Segment(NamedTuple):
    virtual: int
    physical: int
    file_bytes: int
    memory_bytes: int


def regions(map_text: str) -> dict[str, Region]:
    found = {name: Region(int(o, 16), int(n, 16)) for name, o, n in REGION_ROW.findall(map_text)}
    if set(found) != {"FLASH", "RAM"}:
        raise ValueError(f"the map file has regions {sorted(found)}, expected FLASH and RAM")
    return found


def load_segments(elf: bytes) -> list[Segment]:
    if elf[:4] != b"\x7fELF" or elf[4] != 1 or elf[5] != 1:
        raise ValueError("not a 32-bit little-endian ELF file")
    fields = ELF_HEADER.unpack_from(elf)
    offset, entry_size, count = fields[5], fields[9], fields[10]
    if entry_size != PROGRAM_HEADER.size:
        raise ValueError(f"program header size {entry_size}, expected {PROGRAM_HEADER.size}")
    segments = []
    for index in range(count):
        kind, _, virtual, physical, file_bytes, memory_bytes, _, _ = PROGRAM_HEADER.unpack_from(
            elf, offset + index * entry_size
        )
        if kind == PT_LOAD:
            segments.append(Segment(virtual, physical, file_bytes, memory_bytes))
    return segments


def usage(segments: list[Segment], flash: Region, ram: Region) -> Usage:
    flash_end = max(
        (s.physical + s.file_bytes for s in segments if s.file_bytes and flash.holds(s.physical)),
        default=flash.origin,
    )
    ram_end = max(
        (s.virtual + s.memory_bytes for s in segments if s.memory_bytes and ram.holds(s.virtual)),
        default=ram.origin,
    )
    return Usage(flash_end - flash.origin, ram_end - ram.origin)


def rounded(value: Usage) -> Usage:
    return Usage(*(-(-n // ROUND_BYTES) * ROUND_BYTES for n in value))


def over(value: Usage, budget: Usage) -> list[str]:
    return [
        f"{name} is {used} B, over the budget of {limit} B by {used - limit} B"
        for name, used, limit in zip(Usage._fields, value, budget, strict=True)
        if used > limit
    ]


def image_usage(build: Path) -> Usage:
    for zephyr in (build / "zephyr", build / "firmware" / "zephyr", build):
        elf, map_file = zephyr / "zephyr.elf", zephyr / "zephyr.map"
        if elf.is_file() and map_file.is_file():
            found = regions(map_file.read_text(encoding="utf-8", errors="replace"))
            return usage(load_segments(elf.read_bytes()), found["FLASH"], found["RAM"])
    sys.exit(f"no zephyr.elf and zephyr.map in {build}, its zephyr/ or its firmware/zephyr/")


def read_budget(path: Path) -> Usage:
    return Usage(**json.loads(path.read_text(encoding="utf-8")))


def write_budget(path: Path, value: Usage) -> None:
    path.write_text(json.dumps(value._asdict(), indent=2) + "\n", encoding="utf-8", newline="\n")


def selftest() -> None:
    map_text = (
        "Memory Configuration\n\n"
        "Name             Origin             Length             Attributes\n"
        "FLASH            0x0000000000000000 0x00000000000fc000 xr\n"
        "RAM              0x0000000020000000 0x0000000000040000 xw\n"
        "*default*        0x0000000000000000 0xffffffffffffffff\n"
    )
    found = regions(map_text)
    assert found == {"FLASH": Region(0, 0xFC000), "RAM": Region(0x20000000, 0x40000)}
    rows = [
        (PT_LOAD, 0, 0, 309944, 309944),
        (PT_LOAD, 0x20000000, 0x4BAB8, 4152, 4152),
        (PT_LOAD, 0x4CAF0, 0x4CAF0, 4, 4),
        (PT_LOAD, 0x20001038, 0x20001038, 0, 46280),
        (6, 0x30000000, 0x30000000, 99, 99),
    ]
    header = ELF_HEADER.pack(
        b"\x7fELF\x01\x01\x01" + bytes(9),
        2,
        40,
        1,
        0,
        ELF_HEADER.size,
        0,
        0,
        52,
        32,
        len(rows),
        40,
        0,
        0,
    )
    table = b"".join(PROGRAM_HEADER.pack(k, 0, v, p, f, m, 6, 4) for k, v, p, f, m in rows)
    measured = usage(load_segments(header + table), found["FLASH"], found["RAM"])
    assert measured == Usage(314100, 50432), measured
    assert rounded(Usage(314100, 50432)) == Usage(314368, 51200)
    assert over(Usage(2049, 100), Usage(2048, 100)) == [
        "flash_bytes is 2049 B, over the budget of 2048 B by 1 B"
    ]
    assert over(Usage(2048, 100), Usage(2048, 100)) == []
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "budget.json"
        write_budget(path, Usage(4096, 1024))
        assert read_budget(path) == Usage(4096, 1024)
    print("selftest ok")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Fail when the default app image uses more of the FLASH or RAM region than "
        "firmware/size_budget.json allows, measured as the linker's memory usage report does. "
        f"--update sets the budget to the image rounded up to {ROUND_BYTES} B."
    )
    parser.add_argument("build", nargs="?", type=Path, help="the app build folder")
    parser.add_argument("--update", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        selftest()
        return 0
    if args.build is None:
        parser.error("give the app build folder")
    measured = image_usage(args.build)
    if args.update:
        write_budget(BUDGET, rounded(measured))
        print(f"budget: {rounded(measured)} for an image of {measured}")
        return 0
    budget = read_budget(BUDGET)
    problems = over(measured, budget)
    for problem in problems:
        print(f"::error file=firmware/size_budget.json::{problem}")
    print(
        f"FLASH {measured.flash_bytes} of {budget.flash_bytes} B, "
        f"RAM {measured.ram_bytes} of {budget.ram_bytes} B"
    )
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
