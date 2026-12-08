import argparse
import re
import socket
import sys
import time
from pathlib import Path

import serial

ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")


class Board:
    def __init__(self, port, raw_path):
        self.ser = serial.Serial(port, 115200, timeout=0.05)
        self.raw = open(raw_path, "w", encoding="utf-8", newline="\n")
        self.t0 = time.perf_counter()
        self.buf = ""
        self.lines = []

    def pump(self, seconds):
        end = time.perf_counter() + seconds
        while time.perf_counter() < end:
            self.read_once()

    def read_once(self):
        data = self.ser.read(65536)
        if not data:
            return
        now = time.perf_counter() - self.t0
        self.buf += data.decode(errors="replace").replace("\r", "")
        while "\n" in self.buf:
            line, self.buf = self.buf.split("\n", 1)
            line = ANSI.sub("", line)
            self.lines.append((now, line))
            self.raw.write(f"{now:9.3f} {line}\n")

    def send(self, cmd, wait=0.4):
        self.raw.write(f"{time.perf_counter() - self.t0:9.3f} >>> {cmd}\n")
        self.ser.write((cmd + "\r\n").encode())
        self.pump(wait)

    def wait_for(self, pattern, timeout, start=None):
        start = len(self.lines) if start is None else start
        end = time.perf_counter() + timeout
        rx = re.compile(pattern)
        while time.perf_counter() < end:
            self.read_once()
            for _, line in self.lines[start:]:
                if rx.search(line):
                    return line
        raise TimeoutError(pattern)

    def wait_idle(self, timeout):
        end = time.perf_counter() + timeout
        while time.perf_counter() < end:
            start = len(self.lines)
            self.send("ob status", 0.6)
            for _, line in self.lines[start:]:
                if "STATUS busy=0" in line:
                    return line
            self.pump(2.0)
        raise TimeoutError("ob status busy=0")

    def dump(self):
        start = len(self.lines)
        self.send("ob dump", 0.2)
        self.wait_for(r"^END$", 120, start)
        return [line for _, line in self.lines[start:]]

    def close(self):
        self.raw.close()
        self.ser.close()


def write_dump(lines, path):
    keep = [ln for ln in lines if re.match(r"^(RESETS|DUMP|T|S|M) ", ln)]
    Path(path).write_text("\n".join(keep) + "\n", encoding="utf-8")
    return keep


def boots(b, start):
    return sum(1 for _, ln in b.lines[start:] if "*** Booting" in ln)


def run_store(a):
    b = Board(a.port, a.out + ".raw.log")
    b.pump(1.0)
    b.send("ob trace off")
    rows: list[str] = []
    stalls: list[str] = []
    resets = 0
    if a.stall:
        b.send("ob stall on")
    while len(rows) < a.n:
        chunk = min(a.chunk, a.n - len(rows))
        start = len(b.lines)
        b.send(f"ob store {chunk}")
        b.wait_idle(chunk * 6 + 120)
        got = [ln for ln in b.dump() if ln.startswith("S ")]
        if boots(b, start):
            resets += boots(b, start)
            b.pump(5.0)
            if a.stall:
                b.send("ob stall on")
            continue
        if a.stall:
            n0 = len(b.lines)
            b.send("ob stall show", 0.6)
            stalls += [ln for _, ln in b.lines[n0:] if ln.startswith("STALL ")]
        for ln in got:
            f = ln.split()
            rows.append("S " + " ".join([str(len(rows)), *f[2:]]))
    header = f"DUMP store={len(rows)} resets={resets} chunk={a.chunk}"
    Path(a.out + ".dump.txt").write_text(
        "\n".join([header, *rows, *stalls]) + "\n", encoding="utf-8"
    )
    b.close()
    print(f"store n={a.n} rows={len(rows)} resets={resets}")


def run_meas(a):
    b = Board(a.port, a.out + ".raw.log")
    b.pump(1.0)
    b.send(f"ob work {a.sweep} {a.math}")
    b.send(f"ob accel {a.accel}")
    b.send("ob trace on")
    if a.probe:
        b.send(f"ob probe {a.probe}")
    start = len(b.lines)
    b.send(f"ob meas {a.count} {a.interval}")
    b.wait_idle(a.count * (a.interval / 1000 + a.sweep / 1000 + a.math / 1000 + 3) + 60)
    b.send("ob probe 0")
    b.send("ob trace off")
    lines = b.dump()
    if boots(b, start):
        lines = [f"RESETS {boots(b, start)}", *lines]
    keep = write_dump(lines, a.out + ".dump.txt")
    b.send("ob work 0 0")
    b.send("ob accel 0")
    b.close()
    print(f"meas count={a.count} trace_rows={sum(1 for k in keep if k.startswith('T '))}")


def run_log(a):
    b = Board(a.port, a.out + ".raw.log")
    rtt = None
    if a.rtt:
        rtt = socket.create_connection(("127.0.0.1", a.rtt_port))
        rtt.settimeout(0.01)
    b.pump(1.0)
    results = []
    for rep in range(a.reps):
        got = []
        if rtt:
            try:
                while rtt.recv(65536):
                    pass
            except TimeoutError:
                pass
        b.send(f"ob log {a.period} {a.count}", 0.0)
        t_cmd = time.perf_counter()
        rbuf = ""
        done_at = None
        while time.perf_counter() - t_cmd < a.period * a.count / 1000 + 20:
            if rtt:
                try:
                    data = rtt.recv(65536)
                except TimeoutError:
                    data = b""
                if data:
                    now = time.perf_counter() - t_cmd
                    rbuf += data.decode(errors="replace").replace("\r", "")
                    while "\n" in rbuf:
                        line, rbuf = rbuf.split("\n", 1)
                        got.append((now, ANSI.sub("", line)))
                b.read_once()
            else:
                n0 = len(b.lines)
                b.read_once()
                got.extend((t - (t_cmd - b.t0), ln) for t, ln in b.lines[n0:])
            if done_at is None and any("bench done" in ln for _, ln in got[-50:]):
                done_at = time.perf_counter()
            if done_at and time.perf_counter() - done_at > 1.0:
                break
        b.pump(3.5)
        n0 = len(b.lines)
        b.send("ob res", 0.8)
        res = next((ln for _, ln in b.lines[n0:] if ln.startswith("RES ")), "RES missing")
        seqs = set()
        dropped = 0
        for _, ln in got:
            m = re.search(r"bench (\d+)/\d+", ln)
            if m:
                seqs.add(int(m.group(1)))
            m = re.search(r"(\d+) messages dropped", ln)
            if m:
                dropped += int(m.group(1))
        lines_path = f"{a.out}.rep{rep}.lines.txt"
        Path(lines_path).write_text("".join(f"{t:.4f} {ln}\n" for t, ln in got), encoding="utf-8")
        row = (
            f"mode={'rtt' if rtt else 'uart'} period_ms={a.period} count={a.count} rep={rep} "
            f"received={len(seqs)} dropped_reported={dropped} {res}"
        )
        results.append(row)
        print(row)
    Path(a.out + ".summary.txt").write_text("\n".join(results) + "\n", encoding="utf-8")
    b.close()
    if rtt:
        rtt.close()


def run_shell(a):
    b = Board(a.port, a.out + ".raw.log")
    b.pump(1.0)
    for cmd in a.cmd:
        b.send(cmd, a.wait)
    b.close()
    for _, ln in b.lines:
        print(ln)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", default="COM12")
    sub = p.add_subparsers(dest="what", required=True)

    s = sub.add_parser("store")
    s.add_argument("--n", type=int, default=300)
    s.add_argument("--chunk", type=int, default=50)
    s.add_argument("--stall", action="store_true")
    s.add_argument("--out", required=True)
    s.set_defaults(fn=run_store)

    m = sub.add_parser("meas")
    m.add_argument("--count", type=int, default=20)
    m.add_argument("--interval", type=int, default=500)
    m.add_argument("--sweep", type=int, default=0)
    m.add_argument("--math", type=int, default=0)
    m.add_argument("--probe", type=int, default=0)
    m.add_argument("--accel", type=int, default=0)
    m.add_argument("--out", required=True)
    m.set_defaults(fn=run_meas)

    lg = sub.add_parser("log")
    lg.add_argument("--period", type=int, default=10)
    lg.add_argument("--count", type=int, default=300)
    lg.add_argument("--reps", type=int, default=1)
    lg.add_argument("--rtt", action="store_true")
    lg.add_argument("--rtt-port", type=int, default=19021)
    lg.add_argument("--out", required=True)
    lg.set_defaults(fn=run_log)

    sh = sub.add_parser("shell")
    sh.add_argument("cmd", nargs="+")
    sh.add_argument("--wait", type=float, default=1.0)
    sh.add_argument("--out", required=True)
    sh.set_defaults(fn=run_shell)

    a = p.parse_args()
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
