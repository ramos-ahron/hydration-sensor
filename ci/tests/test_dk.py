from pathlib import Path

import pytest

from ci.tools import dk
from ci.tools.dk import SerialPort

SEGGER = dk.SEGGER_USB_VID


def test_shell_port_is_interface_0_of_the_dk_on_windows() -> None:
    ports = [
        SerialPort("COM11", SEGGER, "001050221418", "1-2:x.2"),
        SerialPort("COM12", SEGGER, "001050221418", "1-2:x.0"),
        SerialPort("COM20", SEGGER, "000683000001", "1-3:x.0"),
    ]
    assert dk.select_dk_port(ports, "1050221418") == "COM12"
    assert dk.select_dk_port(ports, "683000001") == "COM20"


def test_shell_port_is_interface_0_of_the_dk_on_linux() -> None:
    ports = [
        SerialPort("/dev/ttyACM1", SEGGER, "001050221418", "1-2:1.2"),
        SerialPort("/dev/ttyACM0", SEGGER, "001050221418", "1-2:1.0"),
    ]
    assert dk.select_dk_port(ports, "1050221418") == "/dev/ttyACM0"


def test_no_port_for_a_dk_that_is_not_connected() -> None:
    ports = [SerialPort("COM12", SEGGER, "001050221418", "1-2:x.0")]
    assert dk.select_dk_port(ports, "999") is None


def test_ports_of_other_vendors_or_without_location_are_ignored() -> None:
    ports = [
        SerialPort("COM3", None, None, None),
        SerialPort("COM4", 0x0403, "1050221418", "1-4:x.0"),
        SerialPort("COM5", SEGGER, "1050221418", None),
    ]
    assert dk.select_dk_port(ports, "1050221418") is None


@pytest.mark.parametrize(
    ("location", "interface"),
    [("1-2:x.0", 0), ("1-2.4:1.2", 2), ("1-2", None), (None, None), ("1-2:x.y", None)],
)
def test_usb_interface_is_read_from_the_location(
    location: str | None, interface: int | None
) -> None:
    assert dk.usb_interface(location) == interface


def test_only_jlink_nrf52840_dks_are_listed_without_leading_zeros() -> None:
    lines = [
        '{"type":"task_begin","data":{"task":{"id":"1"}}}',
        '{"type":"info","data":{"devices":['
        '{"devkit":{"boardVersion":"PCA10056"},"serialNumber":"001050221418","traits":{"jlink":true}},'
        '{"devkit":{"boardVersion":"PCA10040"},"serialNumber":"000682000002","traits":{"jlink":true}},'
        '{"serialNumber":"000683000001","traits":{"jlink":true}},'
        '{"devkit":{"boardVersion":"PCA10056"},"serialNumber":"C0FFEE","traits":{"usb":true}}]}}',
    ]
    assert dk.select_dk_serials(lines) == ["1050221418"]


def test_an_empty_device_list_has_no_dk() -> None:
    assert dk.select_dk_serials(['{"type":"info","data":{"devices":[]}}']) == []


def test_nrfutil_of_the_given_toolchain_wins(tmp_path: Path) -> None:
    for bundle in ("aaa", "bbb"):
        exe = tmp_path / "toolchains" / bundle / "nrfutil" / "bin" / dk.nrfutil_name()
        exe.parent.mkdir(parents=True)
        exe.touch()
    toolchains = tmp_path / "toolchains"
    assert dk.find_nrfutil(toolchains / "bbb", tmp_path) == (
        toolchains / "bbb" / "nrfutil" / "bin" / dk.nrfutil_name()
    )
    assert dk.find_nrfutil(None, tmp_path) == (
        toolchains / "aaa" / "nrfutil" / "bin" / dk.nrfutil_name()
    )
    assert dk.find_nrfutil(None, tmp_path / "none") is None


def test_nrfutil_home_is_next_to_its_bin_folder(tmp_path: Path) -> None:
    exe = tmp_path / "nrfutil" / "bin" / dk.nrfutil_name()
    assert dk.nrfutil_env(exe)["NRFUTIL_HOME"] == str(tmp_path / "nrfutil" / "home")


def test_export_folder_comes_from_hs_export(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("HS_EXPORT", "/x/lx")
    assert dk.default_export() == Path("/x/lx")
