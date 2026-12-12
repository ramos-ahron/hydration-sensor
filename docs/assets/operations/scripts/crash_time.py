import argparse
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Protocol

import serial

BAUD = 115200
PIN_RESET_SETTLE_S = 2.5
DEFAULT_OUT = Path("docs/assets/operations/data/o13/console.txt")


class Port(Protocol):
    @property
    def in_waiting(self) -> int: ...

    def write(self, data: bytes, /) -> int | None: ...

    def read(self, size: int, /) -> bytes: ...


class Console:
    def __init__(self, port: Port, out: Path, dk_serial: str) -> None:
        self.port = port
        self.out = out
        self.dk_serial = dk_serial

    def append(self, text: str) -> None:
        with self.out.open("a", encoding="utf-8", newline="") as f:
            f.write(text + "\n")

    def read_existing(self) -> str:
        return bytes(self.port.read(self.port.in_waiting)).decode("utf-8", errors="replace")

    def send(self, cmd: str, wait_ms: int) -> None:
        self.port.write(f"{cmd}\r\n".encode())
        time.sleep(wait_ms / 1000)
        self.append(f"### {cmd}\n{self.read_existing()}")

    def reset_pin(self) -> None:
        subprocess.run(
            ["nrfjprog", "--pinreset", "-s", self.dk_serial], capture_output=True, check=False
        )
        time.sleep(PIN_RESET_SETTLE_S)
        self.append(self.read_existing())


def run_cases(console: Console, runs: int) -> None:
    for i in range(runs):
        console.append(f"=== A pin reset, nothing waiting {i}")
        console.reset_pin()
    for i in range(runs):
        console.send("hs crash clear", 1500)
        console.append(f"=== B crash waiting, nothing stored {i}")
        console.send("hs crash test panic", 4000)
    for i in range(runs):
        console.append(f"=== C crash waiting, report stored {i}")
        console.send("hs crash test panic", 4000)
    console.send("hs crash clear", 1500)
    for i in range(runs):
        console.append(f"=== D WRITE_ERROR failure report {i}")
        console.send("hs store fault 1", 500)
        console.send("hs press short", 8000)
        console.send("hs store fault 0", 500)
        console.reset_pin()
    console.send("hs crash show", 1500)
    console.send("hs crash clear", 1500)


def main(argv: list[str]) -> int:
    p = argparse.ArgumentParser(description="Drive the boots, crashes and Failure reports of O13.")
    p.add_argument("--port", default="COM12")
    p.add_argument("--serial", default=os.environ.get("HS_DK_SERIAL", "1050221418"))
    p.add_argument("--out", type=Path, default=DEFAULT_OUT)
    p.add_argument("--runs", type=int, default=5)
    args = p.parse_args(argv)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("", encoding="utf-8")
    with serial.Serial(args.port, BAUD) as port:
        run_cases(Console(port, args.out, args.serial), args.runs)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
