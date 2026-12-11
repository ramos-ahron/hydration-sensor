import argparse
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

from elftools.common.exceptions import ELFError
from elftools.elf.elffile import ELFFile
from elftools.elf.sections import NoteSection

from ci.tools import dk

REPO = Path(__file__).resolve().parents[2]
ARCHIVE = REPO / "firmware" / "build-archive"
BENCH_OFF_LINE = "# CONFIG_BENCH_HOOKS is not set"


class FlashError(Exception):
    pass


@dataclass(frozen=True)
class Image:
    hex: Path
    config: Path
    elf: Path
    hint: str


def gnu_build_id(elf: Path) -> str | None:
    with elf.open("rb") as f:
        for section in ELFFile(f).iter_sections():
            if not isinstance(section, NoteSection):
                continue
            for note in section.iter_notes():
                if note["n_type"] == "NT_GNU_BUILD_ID":
                    return str(note["n_desc"])
    return None


def archive_elf(elf: Path) -> None:
    if not elf.is_file():
        print(f"warning: no {elf}, so crash_decode.py cannot resolve addresses for this image.")
        return
    try:
        build_id = gnu_build_id(elf)
    except ELFError as e:
        print(f"warning: {elf} is not a valid ELF ({e}); it is not archived.")
        return
    if build_id is None:
        print(f"warning: {elf} has no GNU build id; it is not archived.")
        return
    try:
        ARCHIVE.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(elf, ARCHIVE / f"{build_id}.elf")
    except OSError as e:
        print(f"warning: {elf} is not archived: {e}")
        return
    print(f"Archived {elf} as firmware/build-archive/{build_id}.elf")


def sysbuild_app(build: Path) -> str:
    domains = build / "domains.yaml"
    if domains.is_file():
        for line in domains.read_text().splitlines():
            if m := re.match(r"^default:\s*(\S+)", line):
                return m.group(1)
    return "firmware"


def locate_image(build: Path | None) -> Image:
    if build is not None:
        app = build / sysbuild_app(build) / "zephyr"
        return Image(
            build / "merged.hex", app / ".config", app / "zephyr.elf", f"Build {build} first."
        )
    app = dk.default_export() / "app"
    return Image(
        app / "merged.hex",
        app / ".config",
        app / "zephyr.elf",
        "Run bash ci/linux-docker.sh build first.",
    )


def is_bench_image(config: Path) -> bool:
    return BENCH_OFF_LINE not in config.read_text().splitlines()


def resolve_serial(nrfutil: Path | None, tool: str) -> str:
    if serial := os.environ.get("HS_DK_SERIAL"):
        return serial
    serials = dk.dk_serials(nrfutil)
    if not serials:
        raise FlashError(f"No nRF52840 DK found by {tool}. Connect the DK, or set HS_DK_SERIAL.")
    if len(serials) > 1:
        joined = ", ".join(serials)
        raise FlashError(f"More than one DK is connected ({joined}). Set HS_DK_SERIAL.")
    return serials[0]


def run_step(nrfutil: Path | None, args: list[str]) -> None:
    if nrfutil is not None:
        code = dk.run_nrfutil(nrfutil, args)
        tool = "nrfutil"
    else:
        code = subprocess.run(["nrfjprog", *args], check=False).returncode
        tool = "nrfjprog"
    if code != 0:
        raise FlashError(f"{tool} {' '.join(args[:2])} failed with exit {code}")


def flash(build: Path | None, toolchain: Path | None, bench: bool, erase_all: bool) -> None:
    image = locate_image(build)
    for f in (image.hex, image.config):
        if not f.is_file():
            raise FlashError(f"No {f}. {image.hint}")
    bench_image = is_bench_image(image.config)
    if bench_image and not bench:
        raise FlashError(
            f"{image.hex} is a bench image. Build the device image with -p always, or pass --bench."
        )

    nrfutil = dk.find_nrfutil(toolchain, dk.default_ncs_root())
    if nrfutil is None and shutil.which("nrfjprog") is None:
        raise FlashError(
            "Neither nrfutil (in an nRF Connect toolchain under "
            f"{dk.default_ncs_root()}/toolchains or HS_NCS_ROOT) nor nrfjprog was found."
        )
    tool = "nrfutil" if nrfutil is not None else "nrfjprog"
    serial = resolve_serial(nrfutil, tool)

    archive_elf(image.elf)

    kind = "bench" if bench_image else "device"
    erase = (
        "a full erase: the Log and the bonds are deleted"
        if erase_all
        else "a sector erase: the Log and the bonds stay"
    )
    built = datetime.fromtimestamp(image.hex.stat().st_mtime).strftime("%Y-%m-%d %H:%M:%S")
    print(
        f"Flashing the {kind} image {image.hex} (built {built}) to DK {serial} "
        f"with {tool}, after {erase}",
        flush=True,
    )
    if nrfutil is not None:
        mode = "ERASE_ALL" if erase_all else "ERASE_RANGES_TOUCHED_BY_FIRMWARE"
        sn = ["--serial-number", serial]
        options = f"chip_erase_mode={mode},verify=VERIFY_READ"
        run_step(
            nrfutil, ["device", "program", "--firmware", str(image.hex), *sn, "--options", options]
        )
        run_step(nrfutil, ["device", "pinreset-enable", *sn])
        run_step(nrfutil, ["device", "reset", "--reset-kind", "RESET_PIN", *sn])
    else:
        erase_arg = "--chiperase" if erase_all else "--sectorerase"
        run_step(None, ["--program", str(image.hex), erase_arg, "--verify", "-s", serial])
        run_step(None, ["--pinresetenable", "-s", serial])
        run_step(None, ["--pinreset", "-s", serial])


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        prog="ci/flash.sh",
        description="Flash the app image to the nRF52840 DK: erase, program, verify, pin reset.",
    )
    parser.add_argument(
        "--bench", action="store_true", help="allow an image with CONFIG_BENCH_HOOKS"
    )
    parser.add_argument(
        "--erase-all",
        action="store_true",
        help="erase the whole chip first, which deletes the Log and the bonds",
    )
    parser.add_argument(
        "--build",
        type=Path,
        help="flash this west build folder instead of the ci/linux-docker.sh build export",
    )
    parser.add_argument(
        "--toolchain", type=Path, help="nRF Connect toolchain folder whose nrfutil to use"
    )
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    try:
        flash(args.build, args.toolchain, args.bench, args.erase_all)
    except (FlashError, RuntimeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
