# Optimizations

This file records each performance question the team measured, and what it decided.
An optimization earns its place with a number (`principles.md`, "Optimize from evidence").
Read this file before you propose a new thread, queue, cache or other optimization: the question may already have an answer.

## Summary

| ID | Question | Before | Proposal | After | Status |
|---|---|---|---|---|---|
| O1 | How long does a Log write block the state machine? | `record_put` median 131 ms | Turn on the NVS name cache | `record_put` median 11 to 17 ms | Kept |
| O2 | Does a Log write need its own storage thread? | Worst case 0.53 s, 6 of 550 calls over 0.3 s | Storage thread that does every flash write in order | - | Open |
| O3 | Why does marking a Record sent still cost 71 ms? | `record_mark_sent` median 71 ms | Keep the sent flags apart from the Record bytes | - | Open |
| O4 | Does the log thread keep up while the Uplink drains a backlog? | 109 and 127 log lines dropped in two 6-minute runs | Faster transport or a larger log buffer | - | Open |
| O5 | Does logging need its own low-priority thread? | Already one: deferred logging, printed by the shell thread at the lowest priority | New logging thread | - | Rejected |
| O6 | Is the sensor thread's 1024 B stack the right size? | Not measured: the DK has no accelerometer | Measure with the thread analyzer on a board with one | - | Open |
| O7 | Is RTT worth it over UART for logs? | UART: about 93 lines/s before drops, 1.3 ms CPU per line | Log backend on RTT, shell stays on UART | RTT: 500 lines/s without a drop, 0.36 ms CPU per line | Open |

## How to add an entry

1. Measure the current behaviour before you change anything.
   Put temporary instrumentation in a scratch copy of `firmware/`, never in the repo.
2. Write the entry with the status `Measured` or `Open` and the number.
3. Decide with the number in front of you: build the proposal, or record why not.
4. After a change, measure again with the same method and fill in "After".
5. Set the status: `Kept`, `Removed` (built, then taken out), `Rejected` (not built) or `Open`.
6. Add a row to the summary table.

A number depends on the board, the build and the flash state.
Each entry names its setup, so a reader can tell whether the number still applies.
After a change of device or storage backend, measure again before you rely on an old number.

## Template

```markdown
## O<n>: <short question>

- Status: Open | Kept | Removed | Rejected
- Date: <YYYY-MM-DD>
- Code: <file or function measured>
- Setup: <board, build, flash state, radio state>
- Method: <how the number was taken, so someone can repeat it>

| Metric | Before | After |
|---|---|---|
| <metric> | <number> | <number or -> |

Proposal: <what would change, and what it costs>
Decision: <keep, remove or reject, and why>
```

## O1: How long does a Log write block the state machine?

- Status: Kept
- Date: 2026-12-06
- Code: `record_put()` from `store_result()` in `fsm/state_measurement.c`, and `record_mark_sent()` from `uplink_process_event()` in `fsm/uplink.c`.
  Both run on the state machine thread, so their run time is the time the state machine cannot handle an event.
- Setup: nRF52840 DK, app build at `7a042a1` with settings on NVS, a Log already in use (no erase).
  Measurement mode continuous at 1 s, so the board stores one Record a second.
  First 60 s advertising, then a laptop connected as the central with `ble_decode.py --count 250`.
- Method: a scratch copy that wraps each call in `k_cycle_get_32()` and logs the microseconds.
  The shell log was captured for 6 minutes and summarized with a script.
  Each run delivered 250 of 250 Records to the laptop with no sequence gaps.

| Metric (ms) | Before: name cache off | After: `CONFIG_SETTINGS_NVS_NAME_CACHE=y` |
|---|---|---|
| `record_put`, advertising: median / p95 / max | 160 / 190 / 357 (n=57) | 11 / 19 / 353 (n=63) |
| `record_put`, connected: median / p95 / max | 132 / 197 / 578 (n=252) | 17 / 110 / 476 (n=275) |
| `record_mark_sent`, connected: median / p95 / max | 92 / 186 / 517 (n=219) | 71 / 111 / 533 (n=212) |
| Calls over 300 ms | 7 of 528 | 6 of 550 |
| RAM / flash cost | - | +512 B / +336 B |

Finding: without the cache, every settings write first looks up the key's NVS ID by reading name entries.
The time grows with each write until a flash page is garbage collected, then drops (a sawtooth from about 130 ms to 190 ms).
The spikes of 0.35 to 0.58 s come about every 40 writes and stay with the cache on.
They fit an NVS page garbage collection, which the cache does not change.

Proposal: `CONFIG_SETTINGS_NVS_NAME_CACHE=y` in `prj.conf`.
It is a Zephyr option and needs no code.
Decision: Kept.
It removes most of the typical stall for 512 B of RAM, with no new thread and no change to the Uplink.

## O2: Does a Log write need its own storage thread?

- Status: Open
- Date: 2026-12-06
- Setup and method: O1, cache on.

| Metric | Now (O1 after) |
|---|---|
| Typical stall per write | 11 to 17 ms for a put, 71 ms for a mark |
| Worst stall | 0.53 s, 6 of 550 calls over 0.3 s |

Proposal: one storage work queue that does every Log write in order, and posts `STORE_DONE` or `WRITE_ERROR`.
Costs: the packet must be built on the storage thread so its Record ID matches the one the Log gives it.
The Uplink must go on before the mark is written, so a reconnect can send a Record again (at least once allows it).
Decision: not built yet.
With the cache on, a stall is short except for the rare page garbage collection.
The event queue holds 16 events, and neither run logged `FSM queue full`.
That is not proof, because both runs also dropped log lines (O4).
Each run did deliver 250 of 250 Records with no sequence gaps.
Build it when a measured problem shows up, for example a dropped event or a late button response.

## O3: Why does marking a Record sent still cost 71 ms?

- Status: Open
- Date: 2026-12-06
- Setup and method: O1, cache on.

`record_mark_sent()` reads the whole Record from flash and writes it again with the sent flag set.
The name cache speeds up the write, but the read (`settings_load_subtree_direct()`) still scans entries.
Proposal: keep the sent flags apart from the Record bytes, so a mark writes only the flags.
This changes the data that the Log keeps in flash, so it needs a migration plan and agreement first.
Decision: none yet.

## O4: Does the log thread keep up while the Uplink drains a backlog?

- Status: Open
- Date: 2026-12-06
- Setup and method: O1. The instrumentation added about 2 log lines a second.

| Metric | Run 1 | Run 2 |
|---|---|---|
| Log lines dropped (`--- n messages dropped ---`) | 109 | 127 |

The drops came while the Uplink sent the backlog of about 60 Records.
Logging is deferred, so a drop loses a log line but does not slow a measurement.
Proposal: measure again without the instrumentation before any change.
If drops remain, a faster transport (RTT instead of UART) or a larger log buffer are the options.
O7 measures the transport: RTT carries at least 5 times the lines that UART does without a drop.
A burst with no pause between lines drops the same in both, so a burst needs a larger `CONFIG_LOG_BUFFER_SIZE`, not RTT.
Decision: none yet.

## O5: Does logging need its own low-priority thread?

- Status: Rejected
- Date: 2026-12-06
- Code: the build `.config` and Zephyr's `subsys/logging/log_core.c` and `subsys/shell/shell.c`.

The app already uses deferred logging (`CONFIG_LOG_MODE_DEFERRED=y`).
The shell is the log backend, and its thread runs at `K_LOWEST_APPLICATION_THREAD_PRIO`.
A log call only copies the message, so printing never slows a sweep.
Decision: Rejected, because it already exists.

## O6: Is the sensor thread's 1024 B stack the right size?

- Status: Open
- Date: 2026-12-06
- Code: `SENSOR_STACK_SIZE` and `K_THREAD_DEFINE(sensor_sampler, ...)` in `sensors/sensor.c`.

The sensor thread runs `sensor_sample_fetch()` and `sensor_channel_get()` on the accelerometer driver, so its stack use depends on the driver and the bus.
The DK has no accelerometer, so the sampler returns `-ENODEV` before it calls the driver, and the thread analyzer there shows only that path.
Proposal: on a board with an accelerometer, run a measurement and read the sampler's peak stack use with the thread analyzer (`CONFIG_THREAD_ANALYZER=y` is in `prj.conf`).
Size the stack to the peak plus a margin, and record both numbers here.
On the same board, check whether a sampler that preempts the sweep changes the AFE timing.
Decision: none yet.

## O7: Is RTT worth it over UART for logs?

- Status: Open
- Date: 2026-12-06
- Code: the log backend.
  Now the shell is the log backend, on the UART at 115200 baud (`CONFIG_SHELL_LOG_BACKEND`).
  The proposal keeps the shell on the UART and sends logs to RTT (`CONFIG_USE_SEGGER_RTT=y`, `CONFIG_LOG_BACKEND_RTT=y`, `CONFIG_SHELL_LOG_BACKEND=n`, `CONFIG_LOG_BACKEND_UART=n`).
- Setup: nRF52840 DK, app build of the working tree after `7a042a1`, BLE advertising, no central connected.
  Both images add `CONFIG_THREAD_RUNTIME_STATS=y` for the CPU numbers.
  The RTT host is `JLinkGDBServerCL -nohalt` with its RTT telnet port, read by a script.
- Method: a scratch copy adds a bench thread at priority 6 and a `logbench run <period_ms> <count>` shell command.
  The thread logs 300 lines of 67 characters, one every `period_ms`, then waits 3 s.
  It measures CPU busy time from the idle thread's run time over the whole window, from the first line to 3 s after the last.
  A host script time-stamps each line as it arrives and counts the sequence numbers it gets.
  Lag is a line's arrival time minus its device time stamp, less the smallest such value in the run, so it shows the delay that builds up, not the absolute delay.
  CPU per line is (busy - idle baseline) x window / 300 lines.
  It includes the bench thread's own wake-ups, which are the same in both images.

| Line period | UART: lines received | RTT: lines received |
|---|---|---|
| 20 ms (50 lines/s) | 300 of 300 (2 runs) | 300 of 300 |
| 10 ms (100 lines/s) | 300 of 300 (4 runs) | 300 of 300 (4 runs) |
| 5 ms (200 lines/s) | 149 of 300 (2 runs) | 300 of 300 |
| 2 ms (500 lines/s) | 88 of 300 | 300 of 300 |
| 0 ms (burst of 300) | 31 of 300 | 31 of 300 |

| Metric | UART | RTT |
|---|---|---|
| Bytes on the wire per line | 85 to 124 (the shell redraws its prompt and colours around a log line) | 99 |
| CPU busy, idle baseline (per mille) | 1 to 2 | 1 |
| CPU busy at 10 ms, window 6.04 s (per mille) | 65 to 66 (4 runs) | 19 to 20 (6 runs, 3 with no probe attached) |
| CPU busy at 20 ms, window 9.04 s (per mille) | 44 to 45 (2 runs) | 14 |
| CPU time per line | 1.3 ms | 0.36 to 0.39 ms |
| Lag at 10 ms, all but the last 10 lines: median / p95 | 87 to 90 / 162 to 167 ms | 63 to 68 / 116 to 120 ms |
| Lag of the last line in a run | 0.16 to 0.95 s | 0.97 to 1.07 s |

Findings:
- UART at 115200 baud holds about 93 to 135 lines a second, depending on how often the shell redraws its prompt.
  Above that, lines are dropped, and the device logs `--- n messages dropped ---`.
- RTT kept every line at 500 a second.
- UART costs about 3.5 times the CPU per line of RTT, about 0.9 ms more for each line.
  A likely cause, not measured: the shell sends through an 8-byte ring buffer (`CONFIG_SHELL_BACKEND_SERIAL_TX_RING_BUFFER_SIZE=8`) with interrupts, so it refills many times for each line.
- RTT with no probe attached costs the same CPU as RTT with a probe.
  So a device in use that has no probe loses nothing by having RTT on.
- A burst with no pause between lines drops 269 of 300 lines in both.
  The 1024 B log buffer fills before the log thread runs, whatever the transport.
- A lone line, or the last few lines of a run, can wait up to 1 s in both.
  The log thread wakes every `CONFIG_LOG_PROCESS_THREAD_SLEEP_MS` (1000 ms) or when 10 messages wait (`CONFIG_LOG_PROCESS_TRIGGER_THRESHOLD`).
  This is a setting of deferred logging, not of the transport.

Power: not measured.
No power meter (a PPK2 or similar) was connected, and the DK cannot measure its own current.
CPU busy time is the part of the power that the log backend changes, and it is the proxy here.
The CPU difference is about 0.9 ms a line, so at a normal log rate (not measured here) it is small next to a measurement.
Not measured, and likely larger than the CPU difference: the current of a UART receiver that stays on so the shell can take commands.
Measure that with a power meter before you decide on power grounds.

Proposal: send logs to RTT and keep the shell on the UART.
Costs: logs need a J-Link and an RTT viewer, so a team member without a probe cannot read them, and the twister suites read their output from the UART.
RAM +704 B, flash -304 B against the UART bench image.
Decision: none yet.
RTT is worth it for heavy logging, such as an Uplink backlog drain (O4) or debugging, but likely not at a normal log rate.
Decide together with the power measurement.
