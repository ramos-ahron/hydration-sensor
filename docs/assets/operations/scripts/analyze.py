import argparse
import csv
import re
import statistics
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DATA = ROOT / "data"
IMG = ROOT / "img"
REPO = ROOT.parents[2]
BEFORE = "#c0504d"
AFTER = "#4f81bd"
THIRD = "#9bbb59"


def enum_names(kind):
    src = (REPO / "firmware/src/fsm/state_common.h").read_text(encoding="utf-8")
    found = re.search(r"typedef enum \{([^}]*)\}\s*" + kind + ";", src)
    if found is None:
        sys.exit(f"no typedef enum {kind} in state_common.h")
    block = found.group(1)
    return [n.strip() for n in re.findall(r"(STATE_\w+)", block)]


EVENTS = [n.replace("STATE_EVENT_", "") for n in enum_names("state_event_e")]
STATES = [n.replace("STATE_", "") for n in enum_names("state_top_e")]
PROBE = EVENTS.index("BATTERY_CHANGED")


def pct(values, p):
    v = sorted(values)
    if not v:
        return float("nan")
    k = (len(v) - 1) * p
    lo = int(k)
    hi = min(lo + 1, len(v) - 1)
    return v[lo] + (v[hi] - v[lo]) * (k - lo)


def ms(us):
    return us / 1000.0


def stats_ms(values_us):
    return {
        "n": len(values_us),
        "median": ms(statistics.median(values_us)) if values_us else float("nan"),
        "p95": ms(pct(values_us, 0.95)),
        "p99": ms(pct(values_us, 0.99)),
        "max": ms(max(values_us)) if values_us else float("nan"),
    }


def fmt(x, nd=1):
    if x != x:
        return "-"
    if abs(x) >= 100:
        return f"{x:.0f}"
    return f"{x:.{nd}f}"


def read_store(name):
    rows = []
    stalls = []
    resets = 0
    for line in (DATA / "store" / f"{name}.dump.txt").read_text().splitlines():
        if line.startswith("S "):
            f = line.split()
            rows.append([int(x) for x in f[1:9]])
        elif line.startswith("STALL "):
            stalls.append(dict(kv.split("=") for kv in line.split()[1:]))
        elif line.startswith("DUMP "):
            m = re.search(r"resets=(\d+)", line)
            resets = int(m.group(1)) if m else 0
    return rows, stalls, resets


def read_trace(path):
    rows = []
    resets = 0
    for line in path.read_text().splitlines():
        if line.startswith("T "):
            rows.append([int(x) for x in line.split()[1:7]])
        elif line.startswith("RESETS "):
            resets = int(line.split()[1])
    return rows, resets


def read_motion(path):
    return [int(ln.split()[2]) for ln in path.read_text().splitlines() if ln.startswith("M ")]


def phase_durations(trace, a, b):
    out = []
    start = None
    for t_ms, _ev, frm, to, _wait, _handle in trace:
        if frm == STATES.index(a[0]) and to == STATES.index(a[1]):
            start = t_ms
        if start is not None and frm == STATES.index(b[0]) and to == STATES.index(b[1]):
            out.append(t_ms - start)
            start = None
    return out


def md_table(header, rows):
    out = ["| " + " | ".join(header) + " |", "|" + "---|" * len(header)]
    out += ["| " + " | ".join(str(c) for c in r) + " |" for r in rows]
    return "\n".join(out)


def store_section(md):
    variants = [
        ("cache_off", "Cache off, run 1 (O1 before)"),
        ("cache_off_run2", "Cache off, run 2, clean state (O1 before)"),
        ("head_run1", "HEAD cache on, run 1 (O1 after)"),
        ("head", "HEAD cache on, run 2, clean state (O1 after)"),
        ("head_run3", "HEAD cache on, run 3, clean state (O1 after)"),
        ("sent_key", "Sent flag as own key, cache 256 (O3 after)"),
        ("head_after_sentkey", "HEAD cache on, with 64 stale keys left by the O3 prototype"),
    ]
    rows = []
    data = {}
    for key, label in variants:
        if not (DATA / "store" / f"{key}.dump.txt").exists():
            continue
        r, stalls, resets = read_store(key)
        data[key] = r
        put = stats_ms([x[1] for x in r])
        mark = stats_ms([x[2] for x in r])
        over = sum(1 for x in r for v in (x[1], x[2]) if v > 300000)
        rows.append(
            [
                label,
                put["n"],
                f"{fmt(put['median'])} / {fmt(put['p95'])} / {fmt(put['max'])}",
                f"{fmt(mark['median'])} / {fmt(mark['p95'])} / {fmt(mark['max'])}",
                f"{over} of {2 * len(r)}",
                resets,
            ]
        )
    md.append("## Log write time (O1, O3)\n")
    md.append(
        md_table(
            [
                "Image",
                "Pairs",
                "record_put ms: median / p95 / max",
                "record_mark_sent ms: median / p95 / max",
                "Calls over 300 ms",
                "Watchdog resets",
            ],
            rows,
        )
    )
    md.append("")

    fig, axes = plt.subplots(1, 2, figsize=(11, 4))
    for ax, col, title in ((axes[0], 1, "record_put"), (axes[1], 2, "record_mark_sent")):
        for key, color, label in (
            ("cache_off", BEFORE, "cache off"),
            ("head", AFTER, "cache on (HEAD)"),
            ("sent_key", THIRD, "sent flag as own key"),
        ):
            if key not in data:
                continue
            v = sorted(ms(x[col]) for x in data[key])
            ax.plot(v, [i / len(v) for i in range(len(v))], color=color, label=label)
        ax.set_xscale("log")
        ax.set_xlabel(f"{title} time (ms, log scale)")
        ax.set_ylabel("fraction of calls")
        ax.set_title(f"{title}: cumulative distribution")
        ax.grid(True, which="both", alpha=0.3)
        ax.legend(loc="lower right")
    fig.tight_layout()
    fig.savefig(IMG / "o1_o3_log_write_cdf.png", dpi=130)
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(11, 3.8))
    for key, color, label in (
        ("cache_off", BEFORE, "cache off"),
        ("head", AFTER, "cache on (HEAD)"),
    ):
        if key in data:
            ax.plot(
                [x[0] for x in data[key]],
                [ms(x[1]) for x in data[key]],
                ".",
                ms=3,
                color=color,
                label=label,
            )
    ax.set_yscale("log")
    ax.set_xlabel("put number")
    ax.set_ylabel("record_put (ms, log)")
    ax.set_title("record_put per call: the sawtooth without the cache, spikes in both")
    ax.grid(True, which="both", alpha=0.3)
    ax.legend()
    fig.tight_layout()
    fig.savefig(IMG / "o1_record_put_series.png", dpi=130)
    plt.close(fig)

    if (DATA / "store" / "no_mirror.dump.txt").exists():
        r_no, _, _ = read_store("no_mirror")
        r_hd = data["head"]
        rows = []
        for label, rr in (("No RAM mirror (before)", r_no), ("HEAD: RAM mirror (after)", r_hd)):
            u = stats_ms([x[3] for x in rr])
            rows.append(
                [label, u["n"], f"{fmt(u['median'], 2)} / {fmt(u['p95'], 2)} / {fmt(u['max'], 2)}"]
            )
        md.append("## Sent-flag RAM mirror in the Log\n")
        md.append(
            md_table(
                ["Image", "Calls", "record_unsent over 64 slots, ms: median / p95 / max"], rows
            )
        )
        md.append("")
        fig, ax = plt.subplots(figsize=(6, 4))
        vals = [
            statistics.median([ms(x[3]) for x in r_no]),
            statistics.median([ms(x[3]) for x in r_hd]),
        ]
        ax.bar([0, 1], vals, color=[BEFORE, AFTER])
        for i, v in enumerate(vals):
            ax.text(i, v, f"{v:.2f} ms" if v < 10 else f"{v:.0f} ms", ha="center", va="bottom")
        ax.set_yscale("log")
        ax.set_xticks([0, 1], ["flash reads\n(no mirror)", "RAM mirror\n(HEAD)"])
        ax.set_ylabel("record_unsent median (ms, log)")
        ax.set_title("Counting unsent Records over 64 Log slots")
        fig.tight_layout()
        fig.savefig(IMG / "mirror_scan.png", dpi=130)
        plt.close(fig)

    stall_rows = []
    for key in ("head", "head_run3", "head_after_sentkey"):
        _, stalls, _ = read_store(key)
        if stalls:
            s = stalls[-1]
            stall_rows.append(
                [
                    key,
                    s["ticks"],
                    fmt(int(s["max_us"]) / 1000, 1),
                    s["lt2ms"],
                    sum(int(s[k]) for k in ("lt5ms", "lt10ms", "lt20ms", "lt40ms", "lt80ms")),
                    int(s["lt160ms"]) + int(s["ge160ms"]),
                ]
            )
    if stall_rows:
        md.append("## Interrupt stalls during Log writes\n")
        md.append(
            md_table(
                [
                    "Image",
                    "1 ms timer ticks",
                    "Longest gap ms",
                    "Gaps under 2 ms",
                    "Gaps 2 to 80 ms",
                    "Gaps 80 ms or more",
                ],
                stall_rows,
            )
        )
        md.append("")


def fsm_section(md, folder, variants, title, png, note):
    rows = []
    series = {}
    for key, label in variants:
        p = DATA / folder / f"{key}.dump.txt"
        if not p.exists():
            continue
        tr, resets = read_trace(p)
        probe = [t[4] for t in tr if t[1] == PROBE]
        handle: dict[str, list[int]] = {}
        for t in tr:
            if t[1] != PROBE:
                handle.setdefault(EVENTS[t[1]], []).append(t[5])
        worst_ev = max(handle, key=lambda e: max(handle[e]))
        s = stats_ms(probe)
        dropped = 0
        m = re.search(r"drops=(\d+)", p.read_text())
        if m:
            dropped = int(m.group(1))
        stores = sum(
            1 for t in tr if t[2] == STATES.index("PROCESSING") and t[3] == STATES.index("IDLE")
        )
        rows.append(
            [
                label,
                stores,
                s["n"],
                f"{fmt(s['median'], 2)} / {fmt(s['p99'])} / {fmt(s['max'])}",
                sum(1 for v in probe if v > 50000),
                f"{worst_ev} {fmt(ms(max(handle[worst_ev])))}",
                dropped,
                resets,
            ]
        )
        series[key] = [(t[0], ms(t[4])) for t in tr if t[1] == PROBE]
    md.append(f"## {title}\n")
    md.append(note)
    md.append("")
    md.append(
        md_table(
            [
                "Image",
                "Records stored",
                "Probes",
                "Probe wait ms: median / p99 / max",
                "Probes late by over 50 ms",
                "Longest handler (event, ms)",
                "Events dropped (queue full)",
                "Watchdog resets",
            ],
            rows,
        )
    )
    md.append("")
    colors = [BEFORE, AFTER, THIRD, "#8064a2", "#f79646"]
    fig, ax = plt.subplots(figsize=(11, 4))
    for (key, label), color in list(zip(variants, colors, strict=False))[:2]:
        if key not in series:
            continue
        pts = series[key]
        t0 = pts[0][0]
        ax.plot(
            [(t - t0) / 1000 for t, _ in pts],
            [w for _, w in pts],
            ".",
            ms=3,
            color=color,
            label=label,
        )
    ax.set_xlabel("time in run (s)")
    ax.set_ylabel("probe event wait (ms)")
    ax.set_title(title + ": how long a state machine event waits")
    ax.grid(True, alpha=0.3)
    ax.legend()
    fig.tight_layout()
    fig.savefig(IMG / png, dpi=130)
    plt.close(fig)


def motion_section(md):
    rows = []
    bars = []
    for sweep in (200, 1000):
        for key, label in (
            ("after", "Window after the sweep (before b297be2)"),
            ("head", "Sensor thread during the sweep (HEAD)"),
        ):
            p = DATA / "motion" / f"{key}_sweep{sweep}.dump.txt"
            if not p.exists():
                continue
            tr, _ = read_trace(p)
            dur = phase_durations(tr, ("IDLE", "MEASURING"), ("MEASURING", "PROCESSING"))
            samples = read_motion(p)
            med = statistics.median(dur)
            cover = (
                "0 (all after the sweep)" if key == "after" else f"{statistics.median(samples):.0f}"
            )
            rows.append(
                [sweep, label, len(dur), f"{med:.0f}", f"{statistics.median(samples):.0f}", cover]
            )
            bars.append(
                (
                    f"{sweep} ms sweep\n{'before' if key == 'after' else 'HEAD'}",
                    med,
                    BEFORE if key == "after" else AFTER,
                )
            )
    md.append("## Motion sampling during the sweep (b297be2)\n")
    md.append(
        md_table(
            [
                "Sweep ms",
                "Image",
                "Measurements",
                "MEASURING time ms (median)",
                "Motion samples",
                "Samples taken while the AFE sweeps",
            ],
            rows,
        )
    )
    md.append("")
    fig, ax = plt.subplots(figsize=(8, 4))
    ax.bar(range(len(bars)), [b[1] for b in bars], color=[b[2] for b in bars])
    for i, b in enumerate(bars):
        ax.text(i, b[1], f"{b[1]:.0f} ms", ha="center", va="bottom")
    ax.set_xticks(range(len(bars)), [b[0] for b in bars])
    ax.set_ylabel("MEASURING state time (ms, median)")
    ax.set_title("Time in MEASURING with a synthetic sweep and a simulated accelerometer")
    fig.tight_layout()
    fig.savefig(IMG / "motion_measuring_time.png", dpi=130)
    plt.close(fig)


def read_log(prefix):
    out = []
    for p in sorted((DATA / "log").glob(f"{prefix}_p*.summary.txt")):
        for line in p.read_text().splitlines():
            d = dict(kv.split("=") for kv in line.split() if "=" in kv)
            out.append(d)
    return out


def log_section(md):
    groups = [
        ("uart_deferred", "UART, deferred (HEAD)"),
        ("uart_immediate", "UART, immediate"),
        ("rtt_deferred", "RTT, deferred"),
    ]
    rows = []
    agg = {}
    for key, label in groups:
        runs = read_log(key)
        by: dict[int, list[dict[str, str]]] = {}
        for r in runs:
            by.setdefault(int(r["period_ms"]), []).append(r)
        agg[key] = by
        for period in sorted(by, reverse=True):
            rs = by[period]
            rec = "/".join(r["received"] for r in rs)
            busy = "/".join(r["busy_permille"] for r in rs)
            call = statistics.median(int(r["call_avg_ns"]) for r in rs) / 1000
            cmax = max(int(r["call_max_ns"]) for r in rs) / 1000
            rows.append([label, period, len(rs), rec, busy, fmt(call, 1), fmt(cmax, 1)])
    md.append("## Logging: deferred vs immediate (O5), UART vs RTT (O7)\n")
    md.append(
        md_table(
            [
                "Image",
                "Line period ms",
                "Runs",
                "Lines received of 300 (per run)",
                "CPU busy per mille (per run)",
                "LOG_INF call time us (median of run averages)",
                "LOG_INF call time us (max)",
            ],
            rows,
        )
    )
    md.append("")
    periods = [20, 10, 5, 2, 0]
    colors = {"uart_deferred": AFTER, "uart_immediate": BEFORE, "rtt_deferred": THIRD}
    fig, axes = plt.subplots(1, 3, figsize=(14, 4))
    for key, label in groups:
        by = agg[key]
        ps = [p for p in periods if p in by]
        xs = [str(p) for p in ps]
        axes[0].plot(
            xs,
            [statistics.median(int(r["received"]) for r in by[p]) for p in ps],
            "o-",
            color=colors[key],
            label=label,
        )
        axes[1].plot(
            xs,
            [statistics.median(int(r["busy_permille"]) for r in by[p]) for p in ps],
            "o-",
            color=colors[key],
            label=label,
        )
        axes[2].plot(
            xs,
            [statistics.median(int(r["call_avg_ns"]) for r in by[p]) / 1000 for p in ps],
            "o-",
            color=colors[key],
            label=label,
        )
    axes[0].set_title("Lines received of 300")
    axes[1].set_title("CPU busy (per mille)")
    axes[2].set_title("LOG_INF call time on the caller (us, log)")
    axes[2].set_yscale("log")
    for ax in axes:
        ax.set_xlabel("line period (ms); 0 = burst")
        ax.grid(True, which="both", alpha=0.3)
    axes[0].legend()
    fig.tight_layout()
    fig.savefig(IMG / "o5_o7_logging.png", dpi=130)
    plt.close(fig)


def thread_cycles(path):
    text = "\n".join(STAMP.sub("", ln) for ln in path.read_text().splitlines())
    out = {}
    rx = (
        r"0x[0-9a-f]+ (\S[^\n]*?)\s*\n\s*options:[^\n]*priority: (-?\d+)[^\n]*\n"
        r"[^\n]*\n\s*Total execution cycles: (\d+)"
    )
    for m in re.finditer(rx, text):
        out[m.group(1).strip()] = (int(m.group(2)), int(m.group(3)))
    return out


STAMP = re.compile(r"^\s*\d+\.\d{3} ")
LABELS = {
    "head": "HEAD, run 1",
    "head_run2": "HEAD, run 2",
    "head_run3": "HEAD, run 3",
    "buf4k": "HEAD with CONFIG_LOG_BUFFER_SIZE=4096 (O4 proposal)",
    "sent_key": "Sent flag as own key (O3 after)",
}


def o4_section(md):
    rows = []
    bars = []
    for raw in sorted((DATA / "o4").glob("*_drain.raw.log")):
        name = raw.name.replace("_drain.raw.log", "")
        if name.endswith(("_before", "_after")):
            continue
        text = raw.read_text()
        dropped = sum(int(n) for n in re.findall(r"(\d+) messages dropped", text))
        dec = (DATA / "o4" / f"{name}_drain.decoder.txt").read_text()
        recs = len(re.findall(r"^#\d+", dec, re.M))
        gaps = re.search(r"(\d+) sequence gaps", dec)
        pk = [
            (int(h) * 3600 + int(m) * 60 + float(s.replace(",", "")), int(q))
            for h, m, s, q in re.findall(
                r"\[(\d+):(\d+):([\d.,]+)\] <inf> ble: Packet seq (\d+) queued", text
            )
        ]
        per = (
            (pk[-1][0] - pk[0][0]) / (pk[-1][1] - pk[0][1]) * 1000 if len(pk) > 1 else float("nan")
        )
        rows.append(
            [LABELS.get(name, name), recs, gaps.group(1) if gaps else "-", f"{per:.0f}", dropped]
        )
        bars.append((LABELS.get(name, name), per, AFTER if name != "sent_key" else THIRD))
    if not rows:
        return
    md.append("## Uplink backlog drain: log drops (O4) and delivery rate (O3)\n")
    md.append(
        md_table(
            [
                "Image",
                "Records delivered",
                "Sequence gaps",
                "Device time per Record delivered (ms)",
                "Log lines dropped",
            ],
            rows,
        )
    )
    md.append("")
    before = DATA / "o4" / "head_run3_before_drain.raw.log"
    after = DATA / "o4" / "head_run3_after_drain.raw.log"
    if before.exists() and after.exists():
        a, b = thread_cycles(before), thread_cycles(after)
        total = sum(b[k][1] - a.get(k, (0, 0))[1] for k in b)
        trows = []
        for k in sorted(b, key=lambda k: -(b[k][1] - a.get(k, (0, 0))[1]))[:6]:
            d = b[k][1] - a.get(k, (0, 0))[1]
            trows.append([k, b[k][0], f"{d / 32768:.2f}", f"{100 * d / total:.1f}"])
        md.append(
            "CPU per thread between the two `kernel thread list` snapshots of HEAD run 3 "
            "(the drain and the idle time around it):\n"
        )
        md.append(md_table(["Thread", "Priority", "CPU s", "Share %"], trows))
        md.append("")
    fig, ax = plt.subplots(figsize=(9, 4))
    ax.barh(range(len(bars)), [b[1] for b in bars], color=[b[2] for b in bars])
    for i, b in enumerate(bars):
        ax.text(b[1], i, f" {b[1]:.0f} ms", va="center")
    ax.set_yticks(range(len(bars)), [b[0] for b in bars])
    ax.set_xlabel("device time per Record delivered (ms)")
    ax.set_title("Uplink drain of 64 Records to the laptop")
    fig.tight_layout()
    fig.savefig(IMG / "o3_o4_uplink_drain.png", dpi=130)
    plt.close(fig)


def footprint_section(md):
    p = DATA / "footprint.csv"
    if not p.exists():
        return
    rows = list(csv.DictReader(p.open()))
    base = {r["image"]: r for r in rows}
    out = []
    pairs = [
        ("head", "HEAD device image"),
        ("cache_off", "HEAD with the name cache off"),
        ("log_immediate", "HEAD with immediate logging"),
        ("log_rtt", "HEAD with logs on RTT"),
        ("pipeline_inline", "HEAD with the pipeline inline"),
        ("motion_after", "HEAD with the motion window after the sweep"),
        ("no_mirror", "HEAD without the sent-flag mirror reads"),
        ("sent_key", "HEAD with the sent flag as its own key, cache 256"),
        ("store_queue", "HEAD with a storage work queue"),
    ]
    h = base["head"]
    for key, label in pairs:
        if key not in base or base[key]["exit"] != "0":
            continue
        r = base[key]
        df = int(r["flash_bytes"]) - int(h["flash_bytes"])
        dr = int(r["ram_bytes"]) - int(h["ram_bytes"])
        out.append(
            [
                label,
                r["flash_bytes"],
                r["ram_bytes"],
                f"{df:+d}" if key != "head" else "-",
                f"{dr:+d}" if key != "head" else "-",
            ]
        )
    for pre, post, label in (
        ("commit_e986465_parent", "commit_e986465", "e986465 Turn on the NVS settings name cache"),
        ("commit_b297be2_parent", "commit_b297be2", "b297be2 Sample motion on a sensor thread"),
    ):
        if pre in base and post in base:
            a, b = base[pre], base[post]
            out.append(
                [
                    label + " (parent to commit)",
                    f"{a['flash_bytes']} to {b['flash_bytes']}",
                    f"{a['ram_bytes']} to {b['ram_bytes']}",
                    f"{int(b['flash_bytes']) - int(a['flash_bytes']):+d}",
                    f"{int(b['ram_bytes']) - int(a['ram_bytes']):+d}",
                ]
            )
    md.append("## Image size (device build, no bench instrument)\n")
    md.append(md_table(["Image", "Flash B", "RAM B", "Flash vs HEAD", "RAM vs HEAD"], out))
    md.append("")


def main():
    argparse.ArgumentParser().parse_args()
    IMG.mkdir(exist_ok=True)
    md = [
        "# Benchmark results",
        "",
        "Generated by `scripts/analyze.py` from the files in `data/`.",
        "",
    ]
    store_section(md)
    fsm_section(
        md,
        "pipeline",
        [
            ("inline", "Pipeline inline on the state machine thread (before)"),
            ("head", "Pipeline work queue (HEAD)"),
        ],
        "Pipeline on its own work queue (e5f2968)",
        "pipeline_queue_probe_wait.png",
        "20 measurements, synthetic 1000 ms sweep (20 % CPU) and 200 ms of math, "
        "probe event every 150 ms.",
    )
    fsm_section(
        md,
        "storeq",
        [
            ("head", "HEAD: put on the state machine thread (O2 before)"),
            ("store_queue", "Put on a storage work queue (O2 after)"),
            ("head_after_sentkey", "HEAD, 64 stale keys in flash (O2 before)"),
            ("store_queue_after_sentkey", "Storage work queue, 64 stale keys in flash (O2 after)"),
            ("inline", "Pipeline inline as well (reference)"),
        ],
        "Log put on a storage work queue (O2)",
        "o2_store_queue_probe_wait.png",
        "150 measurements with a synthetic 100 ms sweep, one record_put each, "
        "probe event every 100 ms.",
    )
    motion_section(md)
    log_section(md)
    o4_section(md)
    footprint_section(md)
    (ROOT / "results.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("\n".join(md))


if __name__ == "__main__":
    main()
