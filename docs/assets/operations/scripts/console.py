import re
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"
IMG = ROOT / "img"
STAMP = re.compile(r"^\s*\d+\.\d{3} ")


def lines_of(rel):
    return [STAMP.sub("", ln) for ln in (DATA / rel).read_text(encoding="utf-8").splitlines()]


def pick(rel, pattern, limit=None, before=0, after=0):
    src = lines_of(rel)
    rx = re.compile(pattern)
    out = []
    for i, ln in enumerate(src):
        if rx.search(ln):
            for j in range(max(0, i - before), min(len(src), i + after + 1)):
                if src[j] not in out:
                    out.append(src[j])
    return out[:limit] if limit else out


def render(name, title, source, lines):
    lines = [ln.replace("uart:~$ ", "").rstrip()[:150] for ln in lines if ln.strip()]
    height = 0.6 + 0.2 * (len(lines) + 2)
    fig = plt.figure(figsize=(13, height))
    fig.patch.set_facecolor("#1e1e1e")
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_axis_off()
    ax.set_facecolor("#1e1e1e")
    text = [f"# {title}", f"# source: docs/assets/operations/data/{source}", "", *lines]
    for i, ln in enumerate(text):
        color = "#9cdcfe" if ln.startswith("#") else "#d4d4d4"
        if re.search(r"dropped|wrn|err|watchdog|RESET", ln, re.I) and not ln.startswith(
            ("#", "laptop:")
        ):
            color = "#f48771"
        ax.text(
            0.01,
            1 - (i + 0.8) / (len(text) + 0.5),
            ln,
            family="monospace",
            fontsize=8.5,
            color=color,
            va="top",
        )
    fig.savefig(IMG / name, dpi=130, facecolor=fig.get_facecolor())
    plt.close(fig)


def main():
    IMG.mkdir(exist_ok=True)
    render(
        "console_wdt_stall.png",
        "1 ms timer gaps during 300 put + mark pairs on HEAD "
        "(ob stall show after each chunk of 50)",
        "store/head.dump.txt",
        pick("store/head.dump.txt", r"^STALL "),
    )
    render(
        "console_wdt_reset.png",
        "Watchdog resets while the sent-key prototype writes the Log (ob store, chunks of 50)",
        "store/sent_key.raw.log",
        [
            ln
            for ln in pick("store/sent_key.raw.log", r"BOOT after watchdog reset", before=12)
            if re.search(r"STATUS|Booting|watchdog", ln)
        ],
    )
    render(
        "console_pipeline_inline_stuck.png",
        "Pipeline inline, probe every 50 ms: the queue fills and ACQUIRED_SAMPLES is lost",
        "pipeline/inline_probe50_stuck.raw.log",
        pick("pipeline/inline_probe50_stuck.raw.log", r"fsm: |FSM queue full", limit=12),
    )
    render(
        "console_logbench.png",
        "Log bench results: 300 lines (ob log <period_ms> 300, then ob res)",
        "log/*.summary.txt",
        [
            ln
            for f in (
                "uart_deferred_p10",
                "uart_immediate_p10",
                "rtt_deferred_p10",
                "uart_deferred_p2",
                "rtt_deferred_p2",
            )
            for ln in (DATA / "log" / f"{f}.summary.txt").read_text().splitlines()[:1]
        ],
    )
    drain = pick(
        "o4/head_run3_drain.raw.log",
        r"Connected|Notifications on|messages dropped|Packet seq 36(2[2-9]|3\d)|Disconnected",
        limit=24,
    )
    decoder = (DATA / "o4" / "head_run3_drain.decoder.txt").read_text().splitlines()
    render(
        "console_o4_drain.png",
        "Uplink drain of 64 Records on HEAD: device log (top) and laptop decoder summary (bottom)",
        "o4/head_run3_drain.raw.log, o4/head_run3_drain.decoder.txt",
        [*drain, "", "laptop: " + decoder[2], "laptop: " + decoder[-1]],
    )


if __name__ == "__main__":
    main()
