import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REF = re.compile(r"\bCONFIG_([A-Z0-9_]+)\b")
DEFINITION = re.compile(r"^[ \t]*(?:menuconfig|config)[ \t]+(\w+)", re.MULTILINE)
DOT_CONFIG_ROW = re.compile(r"^(?:# )?CONFIG_(\w+)", re.MULTILINE)
SCANNED = (
    ":(glob)firmware/**/*.[ch]",
    ":(glob)firmware/**/CMakeLists.txt",
    ":(glob)firmware/**/*.cmake",
    ":(glob)firmware/**/*.overlay",
)
KCONFIGS = (":(glob)firmware/**/Kconfig*",)


def kconfig_symbols(text: str) -> set[str]:
    return set(DEFINITION.findall(text))


def build_symbols(build: Path) -> set[str]:
    sources = build / "zephyr" / "kconfig" / "sources.txt"
    dot_config = build / "zephyr" / ".config"
    if not sources.is_file() or not dot_config.is_file():
        sys.exit(f"{build} is not a Zephyr build folder: no zephyr/kconfig/sources.txt or .config")
    symbols = set(DOT_CONFIG_ROW.findall(dot_config.read_text(encoding="utf-8")))
    for line in sources.read_text(encoding="utf-8").splitlines():
        path = Path(line.strip())
        if path.is_file():
            symbols |= kconfig_symbols(path.read_text(encoding="utf-8", errors="replace"))
    return symbols


def build_folders(roots: list[Path]) -> list[Path]:
    found = set()
    for root in roots:
        for dot_config in root.rglob(".config"):
            zephyr = dot_config.parent
            if zephyr.name == "zephyr" and (zephyr / "kconfig" / "sources.txt").is_file():
                found.add(zephyr.parent)
    return sorted(found)


def references(files: dict[str, str]) -> list[tuple[str, int, str]]:
    found: list[tuple[str, int, str]] = []
    for name, text in sorted(files.items()):
        for number, line in enumerate(text.splitlines(), start=1):
            found.extend((name, number, symbol) for symbol in REF.findall(line))
    return found


def undefined(files: dict[str, str], defined: set[str]) -> list[tuple[str, int, str]]:
    return [ref for ref in references(files) if ref[2] not in defined]


def tracked_files(top: Path, pathspecs: tuple[str, ...]) -> dict[str, str]:
    listing = subprocess.run(
        ["git", "-C", str(top), "ls-files", "-z", "--", *pathspecs],
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    return {name: (top / name).read_text(encoding="utf-8") for name in listing.split("\0") if name}


def defined_by_builds(builds: list[Path]) -> set[str]:
    defined: set[str] = set()
    for build in builds:
        defined |= build_symbols(build)
    return defined


def read_symbol_file(path: Path) -> set[str]:
    return {line.strip() for line in path.read_text(encoding="utf-8").splitlines() if line.strip()}


def write_symbols(roots: list[Path], out: Path) -> int:
    builds = build_folders(roots)
    if not builds:
        sys.exit(f"no Zephyr build folder under {', '.join(map(str, roots))}")
    symbols = defined_by_builds(builds)
    out.write_text("".join(f"{s}\n" for s in sorted(symbols)), encoding="utf-8")
    print(f"wrote {len(symbols)} symbols of {len(builds)} builds to {out}")
    return 0


def check(roots: list[Path], symbol_files: list[Path]) -> int:
    builds = build_folders(roots)
    if not builds and not symbol_files:
        sys.exit(f"no Zephyr build folder under {', '.join(map(str, roots))}")
    top = Path(__file__).resolve().parents[2]
    files = tracked_files(top, SCANNED)
    defined = defined_by_builds(builds)
    for text in tracked_files(top, KCONFIGS).values():
        defined |= kconfig_symbols(text)
    for path in symbol_files:
        defined |= read_symbol_file(path)
    missing = undefined(files, defined)
    for name, number, symbol in missing:
        print(f"::error file={name},line={number}::CONFIG_{symbol} is not defined by any Kconfig")
    refs = references(files)
    print(
        f"CONFIG_ references: {len(refs)} in {len({r[0] for r in refs})} files, "
        f"{len({r[2] for r in refs})} symbols, {len(missing)} undefined, "
        f"{len(defined)} symbols defined by {len(builds)} builds, {len(symbol_files)} symbol files "
        "and the tracked Kconfig files"
    )
    return 1 if missing else 0


def selftest() -> None:
    kconfig = 'config FOO\n\tbool "foo"\nmenuconfig BAR_BAZ\n  int "x"\n# config NOT_ME\n'
    assert kconfig_symbols(kconfig) == {"FOO", "BAR_BAZ"}
    files = {
        "a.c": "#if IS_ENABLED(CONFIG_FOO)\nx = CONFIG_TYPO;\n#endif\n",
        "prj.conf": "CONFIG_BAR_BAZ=y\n# CONFIG_LOG_LEVEL is not set\n",
        "b.c": "MY_CONFIG_FOO; CONFIG_FOOBAR;\n",
    }
    defined = {"FOO", "BAR_BAZ", "LOG_LEVEL"}
    assert undefined(files, defined) == [("a.c", 2, "TYPO"), ("b.c", 1, "FOOBAR")]
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)
        (build / "zephyr" / "kconfig").mkdir(parents=True)
        kfile = build / "Kconfig.src"
        kfile.write_text(kconfig, encoding="utf-8")
        (build / "zephyr" / "kconfig" / "sources.txt").write_text(f"{kfile}\n", encoding="utf-8")
        (build / "zephyr" / ".config").write_text(
            "CONFIG_FROM_TEMPLATE_LOG_LEVEL=3\n# CONFIG_OFF is not set\n", encoding="utf-8"
        )
        assert build_symbols(build) == {"FOO", "BAR_BAZ", "FROM_TEMPLATE_LOG_LEVEL", "OFF"}
        nested = build / "twister" / "suite"
        (nested / "zephyr" / "kconfig").mkdir(parents=True)
        (nested / "zephyr" / ".config").write_text("", encoding="utf-8")
        (nested / "zephyr" / "kconfig" / "sources.txt").write_text("", encoding="utf-8")
        (build / "other" / "zephyr").mkdir(parents=True)
        (build / "other" / "zephyr" / ".config").write_text("", encoding="utf-8")
        assert build_folders([build]) == [build, nested]
        out = build / "symbols.txt"
        write_symbols([build], out)
        assert read_symbol_file(out) == {"FOO", "BAR_BAZ", "FROM_TEMPLATE_LOG_LEVEL", "OFF"}
    print("selftest ok")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Fail when a tracked C, header, CMake or overlay file under firmware/ uses "
        "a CONFIG_ symbol "
        "that no Kconfig defines in the Zephyr build folders found under the given roots."
    )
    parser.add_argument("roots", nargs="*", type=Path, help="folders that hold Zephyr builds")
    parser.add_argument(
        "--symbols",
        action="append",
        default=[],
        type=Path,
        help="a file of symbol names, one per line, from --write-symbols on another machine",
    )
    parser.add_argument(
        "--write-symbols",
        type=Path,
        help="write the symbols that the builds under the roots define to this file, and stop",
    )
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        selftest()
        return 0
    if not args.roots and not args.symbols:
        parser.error("give at least one folder that holds a Zephyr build, or --symbols")
    if args.write_symbols:
        if not args.roots:
            parser.error("--write-symbols needs a folder that holds a Zephyr build")
        return write_symbols(args.roots, args.write_symbols)
    return check(args.roots, args.symbols)


if __name__ == "__main__":
    sys.exit(main())
