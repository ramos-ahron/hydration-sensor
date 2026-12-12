import shutil
from pathlib import Path

import pytest

from ci.tools import dk, flash

REPO = Path(__file__).resolve().parents[2]
FIXTURE_ELF = REPO / "firmware" / "tools" / "tests" / "fixtures" / "crash_fixture.elf"


def test_build_id_is_read_from_the_gnu_note() -> None:
    assert flash.gnu_build_id(FIXTURE_ELF) == "0131cfbf3653dfd6513819242a211dfb5996db0c"


def test_device_image_is_not_a_bench_image(tmp_path: Path) -> None:
    config = tmp_path / ".config"
    config.write_text("CONFIG_A=y\n# CONFIG_BENCH_HOOKS is not set\n")
    assert not flash.is_bench_image(config)


def test_image_with_bench_hooks_is_a_bench_image(tmp_path: Path) -> None:
    config = tmp_path / ".config"
    config.write_text("CONFIG_A=y\nCONFIG_BENCH_HOOKS=y\n")
    assert flash.is_bench_image(config)


def test_west_build_image_is_in_the_default_sysbuild_domain(tmp_path: Path) -> None:
    (tmp_path / "domains.yaml").write_text("default: app\nbuild_dir: x\n")
    image = flash.locate_image(tmp_path)
    assert image.hex == tmp_path / "merged.hex"
    assert image.elf == tmp_path / "app" / "zephyr" / "zephyr.elf"
    assert image.config == tmp_path / "app" / "zephyr" / ".config"


def test_west_build_without_domains_uses_the_firmware_domain(tmp_path: Path) -> None:
    assert flash.locate_image(tmp_path).elf == tmp_path / "firmware" / "zephyr" / "zephyr.elf"


def test_docker_build_image_is_in_the_export_folder(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setenv("HS_EXPORT", str(tmp_path))
    image = flash.locate_image(None)
    assert image.hex == tmp_path / "app" / "merged.hex"
    assert image.elf == tmp_path / "app" / "zephyr.elf"


def test_bench_image_is_refused_without_bench(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    app = tmp_path / "app"
    app.mkdir()
    (app / "merged.hex").write_text(":00000001FF\n")
    (app / ".config").write_text("CONFIG_BENCH_HOOKS=y\n")
    monkeypatch.setenv("HS_EXPORT", str(tmp_path))
    with pytest.raises(flash.FlashError, match="bench image"):
        flash.flash(None, None, bench=False, erase_all=False)


def test_missing_image_names_the_build_command(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setenv("HS_EXPORT", str(tmp_path))
    with pytest.raises(flash.FlashError, match=r"linux-docker\.sh build"):
        flash.flash(None, None, bench=False, erase_all=False)


def device_image(export: Path) -> None:
    app = export / "app"
    app.mkdir()
    (app / "merged.hex").write_text(":00000001FF\n")
    (app / ".config").write_text("# CONFIG_BENCH_HOOKS is not set\n")


def record_steps(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> list[list[str]]:
    steps: list[list[str]] = []
    monkeypatch.setenv("HS_EXPORT", str(tmp_path))
    monkeypatch.setenv("HS_DK_SERIAL", "1050221418")
    monkeypatch.setattr(flash, "ARCHIVE", tmp_path / "archive")
    monkeypatch.setattr(flash, "run_step", lambda _tool, args: steps.append(args))
    device_image(tmp_path)
    return steps


def test_nrfutil_programs_with_sector_erase_then_pin_resets(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    steps = record_steps(monkeypatch, tmp_path)
    monkeypatch.setattr(dk, "find_nrfutil", lambda *_: tmp_path / "nrfutil")
    flash.flash(None, None, bench=False, erase_all=False)
    sn = ["--serial-number", "1050221418"]
    hex_file = str(tmp_path / "app" / "merged.hex")
    options = "chip_erase_mode=ERASE_RANGES_TOUCHED_BY_FIRMWARE,verify=VERIFY_READ"
    assert steps == [
        ["device", "program", "--firmware", hex_file, *sn, "--options", options],
        ["device", "pinreset-enable", *sn],
        ["device", "reset", "--reset-kind", "RESET_PIN", *sn],
    ]


def test_nrfutil_erase_all_erases_the_whole_chip(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    steps = record_steps(monkeypatch, tmp_path)
    monkeypatch.setattr(dk, "find_nrfutil", lambda *_: tmp_path / "nrfutil")
    flash.flash(None, None, bench=False, erase_all=True)
    assert "chip_erase_mode=ERASE_ALL,verify=VERIFY_READ" in steps[0]


def test_nrfjprog_is_used_without_nrfutil(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    steps = record_steps(monkeypatch, tmp_path)
    monkeypatch.setattr(dk, "find_nrfutil", lambda *_: None)
    monkeypatch.setattr(shutil, "which", lambda _name: "nrfjprog")
    flash.flash(None, None, bench=False, erase_all=False)
    hex_file = str(tmp_path / "app" / "merged.hex")
    assert steps == [
        ["--program", hex_file, "--sectorerase", "--verify", "-s", "1050221418"],
        ["--pinresetenable", "-s", "1050221418"],
        ["--pinreset", "-s", "1050221418"],
    ]


def test_main_exits_1_with_the_error(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("HS_EXPORT", str(tmp_path))
    assert flash.main([]) == 1


def test_broken_elf_is_not_archived_and_does_not_stop_the_flash(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    elf = tmp_path / "zephyr.elf"
    elf.write_bytes(b"not an elf")
    monkeypatch.setattr(flash, "ARCHIVE", tmp_path / "archive")
    flash.archive_elf(elf)
    assert "not a valid ELF" in capsys.readouterr().out
    assert not (tmp_path / "archive").exists()
