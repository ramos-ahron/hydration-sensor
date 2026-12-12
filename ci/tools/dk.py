import json
import os
import shutil
import subprocess
import sys
from collections.abc import Iterable, Sequence
from dataclasses import dataclass
from pathlib import Path

from serial.tools import list_ports

SEGGER_USB_VID = 0x1366
SHELL_UART_INTERFACE = 0
NRF52840_DK_BOARD_VERSION = "PCA10056"


@dataclass(frozen=True)
class SerialPort:
    device: str
    vid: int | None
    serial_number: str | None
    location: str | None


def on_windows() -> bool:
    return sys.platform == "win32"


def default_ncs_root() -> Path:
    if env := os.environ.get("HS_NCS_ROOT"):
        return Path(env)
    return Path("C:/ncs") if on_windows() else Path.home() / "ncs"


def default_export() -> Path:
    if env := os.environ.get("HS_EXPORT"):
        return Path(env)
    return Path("C:/ncs/tmp/lx") if on_windows() else Path.home() / ".cache" / "hs" / "lx"


def nrfutil_name() -> str:
    return "nrfutil.exe" if on_windows() else "nrfutil"


def find_nrfutil(toolchain: Path | None, ncs_root: Path) -> Path | None:
    if toolchain is not None:
        exe = toolchain / "nrfutil" / "bin" / nrfutil_name()
        if exe.is_file():
            return exe
    found = sorted((ncs_root / "toolchains").glob(f"*/nrfutil/bin/{nrfutil_name()}"))
    return found[0] if found else None


def nrfutil_env(nrfutil: Path) -> dict[str, str]:
    env = dict(os.environ)
    env["NRFUTIL_HOME"] = str(nrfutil.parent.parent / "home")
    return env


def run_nrfutil(nrfutil: Path, args: Sequence[str]) -> int:
    return subprocess.run([str(nrfutil), *args], env=nrfutil_env(nrfutil), check=False).returncode


def select_dk_serials(lines: Iterable[str]) -> list[str]:
    serials: list[str] = []
    for line in lines:
        if not line.startswith('{"type":"info"'):
            continue
        for device in json.loads(line).get("data", {}).get("devices", []):
            is_jlink = device.get("traits", {}).get("jlink", False)
            board = device.get("devkit", {}).get("boardVersion")
            if is_jlink and board == NRF52840_DK_BOARD_VERSION:
                serials.append(str(device["serialNumber"]).lstrip("0"))
    return serials


def dk_serials(nrfutil: Path | None) -> list[str]:
    if nrfutil is not None:
        done = subprocess.run(
            [str(nrfutil), "device", "list", "--json"],
            env=nrfutil_env(nrfutil),
            capture_output=True,
            text=True,
            check=False,
        )
        if done.returncode != 0:
            tail = " ".join((done.stdout + done.stderr).strip().splitlines()[-3:])
            raise RuntimeError(f"nrfutil device list failed (exit {done.returncode}): {tail}")
        return select_dk_serials(done.stdout.splitlines())
    if shutil.which("nrfjprog") is None:
        return []
    done = subprocess.run(["nrfjprog", "--ids"], capture_output=True, text=True, check=False)
    return [line.strip() for line in done.stdout.splitlines() if line.strip().isdigit()]


def usb_interface(location: str | None) -> int | None:
    if not location or ":" not in location:
        return None
    number = location.rsplit(".", 1)[-1]
    return int(number) if number.isdigit() else None


def select_dk_port(ports: Iterable[SerialPort], serial: str) -> str | None:
    for port in ports:
        if port.vid != SEGGER_USB_VID or not port.serial_number:
            continue
        if port.serial_number.lstrip("0") != serial.lstrip("0"):
            continue
        if usb_interface(port.location) == SHELL_UART_INTERFACE:
            return port.device
    return None


def find_dk_port(serial: str) -> str | None:
    ports = [
        SerialPort(p.device, p.vid, p.serial_number, p.location) for p in list_ports.comports()
    ]
    return select_dk_port(ports, serial)
