# Optimizations

This file records each performance question the team measured, and what it decided.
An optimization earns its place with a number (`principles.md`, "Optimize from evidence").
Read this file before you propose a new thread, queue, cache or other optimization: the question may already have an answer.

The `ci/` scripts named below were PowerShell (`linux.ps1`, `flash.ps1`, `verify.ps1`) when the times were taken.
They are `ci/linux-docker.sh`, `ci/flash.sh` and `ci/verify.sh` now, with the same steps, and this file uses the current names.
The row names in `data/*.csv` keep the old ones.

## Summary

| ID | Question | Before | Change | After | Status |
|---|---|---|---|---|---|
| O1 | How long does a Log write block the state machine? | `record_put` median 120 ms | Turn on the NVS name cache | `record_put` median 11 to 12 ms | Kept |
| O2 | Does a Log write need its own storage thread? | Probe event waits up to 372 ms | Storage work queue (prototype) | Probe event waits up to 2.4 ms | Open |
| O3 | Why does marking a Record sent still cost about 70 ms? | `record_mark_sent` median 66 to 77 ms | Sent flag as its own key (prototype) | Median 6.2 ms, drain 205 ms a Record | Open |
| O4 | Does the log thread keep up while the Uplink drains a backlog? | 7 to 28 log lines dropped a drain | 4 KB log buffer (tested) | 20 dropped | Open |
| O5 | Does logging need its own low-priority thread? | Immediate logging: 10.4 ms a call | Deferred logging, already in use | 15 µs a call | Rejected (already exists) |
| O6 | Is the sensor thread's 1024 B stack the right size? | - | Measure the peak | 336 B with a fake driver | Open |
| O7 | Is RTT worth it over UART for logs? | UART: 151 of 300 lines at 200 lines/s | Log backend on RTT | RTT: 300 of 300 at 500 lines/s | Open |
| O8 | Does the pipeline need its own work queue? | Probe event waits up to 995 ms | Pipeline work queue (`e5f2968`) | Up to 12.7 ms | Kept |
| O9 | Does motion sampling need its own thread? | MEASURING 1332 ms, 0 samples in the sweep | Sensor thread during the sweep (`b297be2`) | 1012 ms, 97 samples in the sweep | Kept |
| O10 | Does the Log need a RAM copy of the sent flags? | `record_unsent` 2772 ms | RAM mirror (since `f80eeab`) | 0.03 ms | Kept |
| O11 | Can a flash page erase trip the watchdog? | 4 watchdog resets in 7 store runs of 300 Log write passes | `CONFIG_TASK_WDT_HW_FALLBACK_DELAY=200` | 0 resets in 7 runs; 4 in 7 runs before, same image otherwise | Kept |
| O12 | Is the app build or flash faster in Docker than on Windows? | Pristine build median 155 s, flash 17.5 s | Build in the `hs-ci` container | `ci/linux-docker.sh build` 67 s pristine, 8.5 s one file, flash 17.3 s | Kept |
| O13 | How long do the Crash report and the Failure report block the state machine? | - | Crash report module (`55587e1`, `a4d2101`) | Boot: 2.3 to 5.3 ms, or 25 to 33 ms with a report to save. ERROR or FAULT entry: 31 to 40 ms. Up to 137 ms with a page erase | Measured |
| O14 | Can `ci/verify.sh` and `ci/linux-docker.sh` start faster? | `verify.sh` app build 225 s on Windows; `linux-docker.sh build` with no change 4.0 s | App build in Docker; `docker build` only when `ci/Dockerfile` changed | App build 75 s; no-change build 2.2 s | Kept |
| O15 | Which boot step sets the main thread's stack peak? | 960 B at boot, not traced | - | 984 of 2048 B, set by `ble_init()`; normal use adds nothing | Measured |

The data, scripts and steps for every number dated 2026-12-08 are in [`docs/assets/operations/`](assets/operations/README.md).
[`results.md`](assets/operations/results.md) has all the generated tables.

## How to add an entry

1. Measure the current behaviour before you change anything.
   Put temporary instrumentation in a scratch copy of `firmware/`, never in the repo.
2. Write the entry with the status `Measured` or `Open` and the number.
3. Decide with the number in front of you: build the proposal, or record why not.
4. After a change, measure again with the same method and fill in "After".
5. Set the status: `Kept`, `Removed` (built, then taken out), `Rejected` (not built) or `Open`.
6. Add a row to the summary table.
7. Put the scripts, raw data and charts under `docs/assets/operations/`, and write the steps in its README.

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

## The bench of 2026-12-08

Most entries below use one bench.
This section describes it once.

- Board: nRF52840 DK.
  No AFE and no accelerometer are connected.
- Code: repo HEAD `260ce09`, plus the bench patches in `docs/assets/operations/patches/`.
  Patch `0001` adds the `ob` shell commands behind `CONFIG_BENCH_HOOKS`.
  The patches `0004` to `0008` each make one "before" or "after" image.
- Build: `bench.conf` (bench hooks, timer measurement mode, thread runtime stats, DWT timing functions).
- Flash: each image is flashed with a sector erase.
  The settings partition stays, so the Log keeps its Records and the laptop stays bonded.
- Radio: advertising, no central connected, except in the Uplink drains (O3, O4).
- Synthetic load: `ob work <sweep_ms> <math_ms>` replaces the AFE sweep and the math with a busy loop of the same length.
  `ob accel 1` replaces the accelerometer with a fake driver.
- Probe: `ob probe <ms>` posts an event to the state machine from a `k_timer`.
  The bench records how long each event waits in the queue and how long its handler runs.
- Time stamps: `k_cycle_get_32()`, which counts the 32768 Hz RTC (30.5 µs a tick).
  The `LOG_INF` call time uses the DWT cycle counter.

The patches change only a scratch copy.
The image size numbers come from clean device builds with no bench instrument (`data/footprint.csv`).
The device image at HEAD is 314084 B of flash and 50432 B of RAM.

## O1: How long does a Log write block the state machine?

- Status: Kept
- Date: 2026-12-06, measured again 2026-12-08
- Code: `record_put()` from `state_processing_store_result()` in `fsm/state_processing.c`, and `record_mark_sent()` from `uplink_process_event()` in `uplink/uplink.c`.
  When this was measured, the two calls were in `store_result()` in `fsm/state_measurement.c` and in `fsm/uplink.c`, which is where the bench patches apply.
  Both run on the state machine thread, so their run time is the time the state machine cannot handle an event.

### Measurement of 2026-12-08

- Setup: the bench above.
  Images: HEAD (cache on) and HEAD with `cache_off.conf` (`CONFIG_SETTINGS_NVS_NAME_CACHE=n`).
  "Clean state" means after the cleanup in O3, with only the Log and the bond in the settings partition.
- Method: `ob store 300` calls `record_put()`, `record_mark_sent()`, `record_unsent()` and `record_next_unsent()` 300 times in a row on the shell thread, and times each call.
  The host script `obench_host.py store` runs it in chunks of 50 and counts any reboot.

| Run | `record_put` ms: median / p95 / max | `record_mark_sent` ms: median / p95 / max | Watchdog resets |
|---|---|---|---|
| Cache off, run 1 (before) | 120 / 169 / 531 | 112 / 177 / 517 | 0 |
| Cache off, run 2, clean state (before) | 121 / 159 / 540 | 105 / 165 / 504 | 1 |
| Cache on, run 1 (after) | 10.6 / 107 / 810 | 77.0 / 117 / 473 | 0 |
| Cache on, run 2, clean state (after) | 12.2 / 121 / 698 | 66.1 / 142 / 473 | 0 |
| Cache on, run 3, clean state (after) | 10.8 / 103 / 457 | 71.3 / 112 / 476 | 0 |
| Cache on, 64 stale keys in flash | 150 / 222 / 870 | 247 / 282 / 1101 | 0 |

| Cost | Flash | RAM |
|---|---|---|
| `e986465` "Turn on the NVS settings name cache", clean device build | +336 B | +512 B |

![record_put and record_mark_sent, cumulative distribution](assets/operations/img/o1_o3_log_write_cdf.png)

![record_put per call](assets/operations/img/o1_record_put_series.png)

Findings:
- The cache cuts the median `record_put` by about 10 times, from 120 ms to 11 ms.
- The cache cuts `record_mark_sent` much less, from about 110 ms to about 70 ms.
  O3 explains why.
- Without the cache, the put time climbs as names fill a flash page.
  It drops after a garbage collection, which makes the sawtooth in the second chart.
- About 1 % of the calls take longer than 300 ms, with or without the cache.
  These calls fit an NVS page garbage collection, which the cache does not change.
- The cache has a ceiling.
  It holds 128 names (`CONFIG_SETTINGS_NVS_NAME_CACHE_SIZE`).
  The Log uses 64 names, one for each slot (`CONFIG_RECORD_SLOTS=64`).
  When the O3 prototype left 64 more names in flash, the median put went to 150 ms, slower than with no cache at all.
  The likely cause is that the names no longer fit in the cache, so most lookups miss.
  This was not checked in the cache code.
  If the Log grows past about 100 slots, or other modules add many settings names, raise the cache size with it and measure again.

### Measurement of 2026-12-06

- Setup: nRF52840 DK, app build at `7a042a1` with settings on NVS, a Log already in use (no erase).
  Measurement mode continuous at 1 s, so the board stores one Record a second.
  First 60 s advertising, then a laptop connected as the central with `ble_decode.py --count 250`.
- Method: a scratch copy that wraps each call in `k_cycle_get_32()` and logs the microseconds.
  Each run delivered 250 of 250 Records to the laptop with no sequence gaps.

| Metric (ms) | Before: name cache off | After: `CONFIG_SETTINGS_NVS_NAME_CACHE=y` |
|---|---|---|
| `record_put`, advertising: median / p95 / max | 160 / 190 / 357 (n=57) | 11 / 19 / 353 (n=63) |
| `record_put`, connected: median / p95 / max | 132 / 197 / 578 (n=252) | 17 / 110 / 476 (n=275) |
| `record_mark_sent`, connected: median / p95 / max | 92 / 186 / 517 (n=219) | 71 / 111 / 533 (n=212) |
| Calls over 300 ms | 7 of 528 | 6 of 550 |

Proposal: `CONFIG_SETTINGS_NVS_NAME_CACHE=y` in `prj.conf`.
It is a Zephyr option and needs no code.
Decision: Kept.
It removes most of the typical stall for 512 B of RAM, with no new thread and no change to the Uplink.
Both measurements agree.

## O2: Does a Log write need its own storage thread?

- Status: Open
- Date: 2026-12-06, prototype measured 2026-12-08
- Code: `store_computed_result()` in the state machine, which calls `record_put()` on the state machine thread.
- Setup: the bench above, clean state.
  Before: HEAD.
  After: patch `0008`, which moves the put to a storage work queue (priority 6, 2048 B stack).
  The work item posts `TX_KICK`, then `STORE_DONE` or `WRITE_ERROR`.
- Method: 150 measurements, one every 300 ms, with a 100 ms synthetic sweep.
  Each measurement stores one Record.
  A probe event every 100 ms shows how long an event waits for the state machine.

| Metric | Before: put on the state machine thread | After: storage work queue |
|---|---|---|
| Records stored | 150 | 150 |
| Probe wait ms: median / p99 / max | 0.03 / 82.6 / 372 | 0.03 / 0.1 / 2.4 |
| Probes late by more than 50 ms | 9 of 663 | 0 of 662 |
| Longest handler | `COMPUTE_DONE` 438 ms | `STORE_DONE` 2.9 ms |
| Events dropped (queue full) | 0 | 0 |
| Flash / RAM, clean device build | - | +80 B / +2368 B |

With the 64 stale names from O3 still in flash, the before image was worse (probe wait max 794 ms, 55 probes late).
The after image stayed at a 2.2 ms maximum.

![Probe wait with and without the storage work queue](assets/operations/img/o2_store_queue_probe_wait.png)

Findings:
- The work queue takes the Log write off the state machine thread.
  The longest wait for an event drops from 372 ms to 2.4 ms.
- The probe comes from a timer interrupt.
  A flash page erase halts the CPU, so the probe interrupt waits too.
  So the probe cannot show a halt, and the "after" number does not mean that no event ever waits 85 ms.
  O11 measures the halt.
- No event was lost in either image.
  The 16-event queue did not fill at this load.

Proposal: keep the storage work queue of patch `0008`.
Costs:
- 2368 B of RAM for the stack and the queue.
- The packet must be built on the storage thread, so its Record ID matches the one the Log gives it.
- The Uplink must go on before the mark is written, so a reconnect can send a Record again (at least once allows it).
- The prototype has no ztest suite.
Decision: none yet.
The prototype shows the gain.
The team must decide whether a 372 ms worst-case wait is a problem for the device, for example for a button press.

## O3: Why does marking a Record sent still cost about 70 ms?

- Status: Open
- Date: 2026-12-06, prototype measured 2026-12-08
- Code: `record_mark_sent()` in `storage/record.c`.

`record_mark_sent()` reads the whole Record from flash and writes it again with the sent flag set.
The name cache speeds up the write, but the read (`settings_load_subtree_direct()`) still scans entries.

- Setup: the bench above.
  After: patch `0007`, which writes the sent flag as its own 2-byte key (`hs/s/<slot>`) and does not read the Record.
  The prototype doubles the number of Log names, so it uses `cache_256.conf` (a cache of 256 names, +512 B RAM).
  The prototype does not restore the sent flags at boot, so it is for timing only.
- Method: the O1 method for the write times.
  The Uplink drain: `drain.sh` stores 64 Records with no central connected, then lets the laptop take them with `ble_decode.py --count 64`.
  The time a Record is the device time from the first to the last queued packet, divided by the number of packets between them.

| Metric | Before: HEAD | After: sent flag as its own key |
|---|---|---|
| `record_mark_sent` ms: median / p95 / max | 66 to 77 / 112 to 142 / 473 to 476 | 6.2 / 141 / 183 |
| `record_put` ms: median | 10.6 to 12.2 | 11.7 |
| Uplink drain, ms a Record | 366 to 450 (3 runs) | 205 (1 run) |
| Records delivered, sequence gaps | 64, 0 (each run) | 64, 0 |
| Watchdog resets in 300 passes | 0 (3 runs) | 3 |

![Uplink drain of 64 Records](assets/operations/img/o3_o4_uplink_drain.png)

Findings:
- Writing only the flag cuts the median mark time by about 11 times.
- The Uplink delivers a Record in about half the time.
- The prototype run had 3 watchdog resets.
  It writes more often to flash, so it does more page erases.
  O11 has the details.
- After the run, the 64 `hs/s/` names stayed in flash and slowed HEAD down (see O1).
  They were deleted with the settings shell (`settings delete`) before the clean-state runs.
  The captures are in `data/cleanup/`: 64 names before, 0 after.

Proposal: keep the sent flags apart from the Record bytes, so a mark writes only the flag.
Costs: this changes the data that the Log keeps in flash.
It needs boot recovery of the flags, a migration of Logs already in use, a larger name cache, and agreement first.
Decision: none yet.

## O4: Does the log thread keep up while the Uplink drains a backlog?

- Status: Open
- Date: 2026-12-06, measured again 2026-12-08
- Setup: the bench above, with the drain of O3.
  The laptop is the central.
- Method: count the `--- n messages dropped ---` lines in the serial capture of each drain.
  `kernel thread list` before and after the drain gives the CPU time of each thread.

| Image | Records delivered | Log lines dropped |
|---|---|---|
| HEAD, run 1 | 64 | 28 |
| HEAD, run 2 | 64 | 7 |
| HEAD, run 3 | 64 | 28 |
| HEAD with `CONFIG_LOG_BUFFER_SIZE=4096` | 64 | 20 |
| Sent flag as its own key (O3) | 64 | 23 |

CPU time of each thread between the two snapshots of HEAD run 3:

| Thread | Priority | CPU s |
|---|---|---|
| main (the state machine) | 0 | 23.40 |
| BT RX WQ | -8 | 0.24 |
| shell_uart (prints the log) | 14 | 0.08 |
| idle | 15 | 91.97 |

On 2026-12-06, with more instrumentation (about 2 log lines a second more), two 6-minute runs dropped 109 and 127 lines.

![Serial capture during a drain](assets/operations/img/console_o4_drain.png)

Findings:
- A larger log buffer does not stop the drops.
  4096 B dropped 20 lines, inside the range of HEAD (7 to 28).
- The Uplink is CPU bound.
  At 366 ms a Record, 64 Records take about 23.4 s, which is the CPU time of the main thread.
  So the main thread ran for most of the drain.
- The shell thread prints the log at priority 14, below the main thread at priority 0.
  It got 0.08 s of CPU during the drain, so the log buffer filled and dropped lines.
- Logging is deferred, so a drop loses a log line but does not slow the Uplink.

Proposal: make the Uplink use less CPU, for example with O3, then measure again.
O3 halved the drain time but still dropped 23 lines in one run.
A faster transport (O7) helps only if the shell thread gets CPU time to send.
Decision: none yet.

## O5: Does logging need its own low-priority thread?

- Status: Rejected
- Date: 2026-12-06, measured 2026-12-08
- Code: the build `.config` and Zephyr's `subsys/logging/log_core.c` and `subsys/shell/shell.c`.

The app already uses deferred logging (`CONFIG_LOG_MODE_DEFERRED=y`).
The shell is the log backend, and its thread runs at `K_LOWEST_APPLICATION_THREAD_PRIO`.
A log call only copies the message, and the shell thread prints it later.

- Setup: the bench above.
  Before: HEAD with `log_immediate.conf` (`CONFIG_LOG_MODE_IMMEDIATE=y`), which prints on the caller's thread.
  After: HEAD (deferred).
- Method: `ob log <period_ms> 300` logs 300 numbered lines from a bench thread at priority 6.
  The bench times each `LOG_INF` call with the DWT counter, and the CPU busy time from the idle thread's run time.
  The host counts the lines it receives.

| Metric, one line every 20 ms | Immediate | Deferred (HEAD) |
|---|---|---|
| `LOG_INF` call time on the caller, median | 10392 µs | 15.6 µs |
| CPU busy (per mille) | 258 | 44 |
| Lines received of 300 | 300 | 300 |
| Flash / RAM, clean device build | -2568 B / -3520 B | - |

![Logging: lines received, CPU and call time](assets/operations/img/o5_o7_logging.png)

Findings:
- An immediate log call blocks its caller for about 10.4 ms, about the time the UART needs to send one line at 115200 baud.
  A deferred call takes about 15 µs.
- Immediate logging keeps every line at every rate, because the caller waits.
  Deferred logging drops lines above about 100 lines a second (O7).
- Immediate logging saves 3520 B of RAM, but a 10 ms stall in a sweep or in the state machine is not acceptable.

Decision: Rejected.
Deferred logging is the low-priority logging thread, and it is already in use.

## O6: Is the sensor thread's 1024 B stack the right size?

- Status: Open
- Date: 2026-12-06, measured 2026-12-08
- Code: `SENSOR_STACK_SIZE` and `K_THREAD_DEFINE(sensor_sampler, ...)` in `sensors/sensor.c`.

The sensor thread runs `sensor_sample_fetch()` and `sensor_channel_get()` on the accelerometer driver, so its stack use depends on the driver and the bus.
The DK has no accelerometer.

- Setup: the bench above.
  `ob accel 1` turns on a fake driver, so the sampler runs its full loop instead of returning `-ENODEV`.
- Method: 5 measurements with a 1000 ms sweep, then `kernel thread list` for the peak stack use.

| Path | Peak stack use |
|---|---|
| No accelerometer (`-ENODEV`) | 312 of 1024 B |
| Fake driver, full sampling loop | 336 of 1024 B (32 %) |

Findings:
- The sampler's own code uses about 336 B.
- A real driver adds its own frames and the bus driver's frames, so 336 B is a lower bound.

Proposal: on a board with the accelerometer, run a measurement and read the sampler's peak stack use with `kernel thread list` or the thread analyzer.
Size the stack to the peak plus a margin, and record both numbers here.
Decision: none yet.

## O7: Is RTT worth it over UART for logs?

- Status: Open
- Date: 2026-12-06, measured again 2026-12-08
- Code: the log backend.
  Now the shell is the log backend, on the UART at 115200 baud (`CONFIG_SHELL_LOG_BACKEND`).
  The proposal keeps the shell on the UART and sends logs to RTT (`CONFIG_USE_SEGGER_RTT=y`, `CONFIG_LOG_BACKEND_RTT=y`, `CONFIG_SHELL_LOG_BACKEND=n`, `CONFIG_LOG_BACKEND_UART=n`).

### Measurement of 2026-12-08

- Setup: the bench above.
  RTT image: HEAD with `log_rtt.conf`.
  The RTT host is `JLinkGDBServerCL -nohalt` (J-Link V8.76) with its RTT telnet port.
- Method: the O5 method.

| Line period | UART: lines received of 300 | RTT: lines received of 300 |
|---|---|---|
| 20 ms (50 lines/s) | 300, 300 | 300, 300 |
| 10 ms (100 lines/s) | 300, 300, 300 | 300, 300, 300 |
| 5 ms (200 lines/s) | 151 | 300 |
| 2 ms (500 lines/s) | 88 | 300 |
| 0 ms (burst of 300) | 31 | 31 |

| Metric | UART | RTT |
|---|---|---|
| CPU busy at 20 ms (per mille) | 44 | 13 |
| CPU busy at 10 ms (per mille) | 66 | 19 to 20 |
| `LOG_INF` call time, median | 14 to 16 µs | 15 µs |
| Flash / RAM, clean device build | - | -300 B / +640 B |

![Serial capture of a log bench run](assets/operations/img/console_logbench.png)

These numbers repeat the ones of 2026-12-06 below.

### Measurement of 2026-12-06

- Setup: nRF52840 DK, app build of the working tree after `7a042a1`, BLE advertising, no central connected.
- Method: a bench thread at priority 6 logs 300 lines of 67 characters, one every `period_ms`, then waits 3 s.
  A host script time-stamps each line and counts the sequence numbers.
  CPU per line is (busy - idle baseline) x window / 300 lines.

| Metric | UART | RTT |
|---|---|---|
| Lines received at 5 ms | 149 of 300 (2 runs) | 300 of 300 |
| Bytes on the wire per line | 85 to 124 (the shell redraws its prompt and colours around a log line) | 99 |
| CPU busy at 10 ms (per mille) | 65 to 66 (4 runs) | 19 to 20 (6 runs, 3 with no probe attached) |
| CPU time per line | 1.3 ms | 0.36 to 0.39 ms |
| Lag at 10 ms, all but the last 10 lines: median / p95 | 87 to 90 / 162 to 167 ms | 63 to 68 / 116 to 120 ms |
| Lag of the last line in a run | 0.16 to 0.95 s | 0.97 to 1.07 s |

Findings:
- UART at 115200 baud holds about 100 lines a second.
  Above that, lines are dropped, and the device logs `--- n messages dropped ---`.
- RTT kept every line at 500 a second.
- UART costs about 3.5 times the CPU per line of RTT.
  A likely cause, not measured: the shell sends through an 8-byte ring buffer (`CONFIG_SHELL_BACKEND_SERIAL_TX_RING_BUFFER_SIZE=8`) with interrupts, so it refills many times for each line.
- RTT with no probe attached costs the same CPU as RTT with a probe.
- A burst with no pause between lines drops 269 of 300 lines in both.
  The log buffer fills before the log thread runs, whatever the transport.
- A lone line, or the last few lines of a run, can wait up to 1 s in both.
  The log thread wakes every `CONFIG_LOG_PROCESS_THREAD_SLEEP_MS` (1000 ms) or when 10 messages wait (`CONFIG_LOG_PROCESS_TRIGGER_THRESHOLD`).

Power: not measured.
No power meter (a PPK2 or similar) was connected, and the DK cannot measure its own current.
CPU busy time is the part of the power that the log backend changes, and it is the proxy here.
Not measured, and likely larger than the CPU difference: the current of a UART receiver that stays on so the shell can take commands.

Proposal: send logs to RTT and keep the shell on the UART.
Costs: logs need a J-Link and an RTT viewer, so a team member without a probe cannot read them.
Also, the twister suites read their output from the UART.
Decision: none yet.
RTT is worth it for heavy logging, such as debugging, but likely not at a normal log rate.
During an Uplink drain (O4), the log thread gets almost no CPU, so RTT alone does not stop those drops.
Decide together with the power measurement.

## O8: Does the pipeline need its own work queue?

- Status: Kept
- Date: 2026-12-08
- Code: `pipeline_measure()` and `pipeline_process()` in `pipeline/pipeline.c`, added in `e5f2968` "Add the measurement pipeline".
  They submit the sweep and the math to the pipeline work queue, so the state machine thread only posts and waits for an event.
- Setup: the bench above.
  Before: patch `0004`, which calls the sweep and the math handlers directly on the state machine thread.
  After: HEAD.
- Method: 20 measurements, one every 500 ms, with a 1000 ms synthetic sweep and 200 ms of synthetic math.
  A probe event every 150 ms.

| Metric | Before: inline on the state machine thread | After: pipeline work queue |
|---|---|---|
| Records stored | 20 | 20 |
| Probe wait ms: median / p99 / max | 146 / 974 / 995 | 0.03 / 2.6 / 12.7 |
| Probes late by more than 50 ms | 147 of 243 | 0 of 244 |
| Longest handler | `TIMER_TRIGGER` 1005 ms | `COMPUTE_DONE` 14.7 ms |
| Flash / RAM, clean device build | -16 B / 0 B | - |

![Probe wait with and without the pipeline work queue](assets/operations/img/pipeline_queue_probe_wait.png)

With a probe every 50 ms, the inline image lost events.
The 16-event queue filled during the sweep, `ACQUIRED_SAMPLES` was dropped, and the state machine stayed in MEASURING.

![The inline image stuck in MEASURING](assets/operations/img/console_pipeline_inline_stuck.png)

Decision: Kept.
Without the work queue, the state machine cannot handle any event for the whole sweep.
If the queue fills, it can lose the event that ends the measurement.
Patch `0004` removes only the calls and keeps the work queue and its stack, so the size table does not show their cost.

## O9: Does motion sampling need its own thread?

- Status: Kept
- Date: 2026-12-08
- Code: the sensor thread in `sensors/sensor.c`, added in `b297be2` "Sample motion on a sensor thread during the sweep".
  The thread samples the accelerometer while the AFE sweeps, so the motion check covers the sweep itself.
- Setup: the bench above, with the fake accelerometer.
  Before: patch `0005`, which reads a window of 32 samples after the sweep, as before `b297be2`.
  After: HEAD.
- Method: 20 measurements, one every 500 ms, with a synthetic sweep of 200 ms and of 1000 ms.
  The bench records the time in MEASURING and the number of motion samples taken during the sweep.

| Sweep | Image | MEASURING time, median | Motion samples | Samples during the sweep |
|---|---|---|---|---|
| 200 ms | Before: window after the sweep | 531 ms | 32 | 0 |
| 200 ms | After: sensor thread | 328 ms | 32 | 32 |
| 1000 ms | Before: window after the sweep | 1332 ms | 32 | 0 |
| 1000 ms | After: sensor thread | 1012 ms | 97 | 97 |

| Cost | Flash | RAM |
|---|---|---|
| `b297be2`, clean device build | +564 B | +960 B |

![Time in MEASURING](assets/operations/img/motion_measuring_time.png)

Findings:
- Before, no motion sample was taken while the AFE swept, so motion during the sweep could not cause a Reject.
- The sensor thread samples during the whole sweep and ends MEASURING 200 to 320 ms sooner.

Decision: Kept.
It is the only one of the two designs that checks motion while the AFE measures.
It costs 564 B of flash and 960 B of RAM.

## O10: Does the Log need a RAM copy of the sent flags?

- Status: Kept
- Date: 2026-12-08
- Code: `mirror[]` in `storage/record.c`, since `f80eeab` "Implement the record on NVS".
  The Log keeps a RAM copy of each slot's valid and sent flags, so `record_unsent()` and `record_next_unsent()` do not read flash.
- Setup: the bench above.
  Before: patch `0006`, which reads the sent flag of each slot from flash.
  After: HEAD.
- Method: the O1 method.
  Each pass of the before image took about 22 s, so it ran 60 passes in chunks of 20.

| Metric | Before: read from flash | After: RAM mirror |
|---|---|---|
| `record_unsent()` over 64 slots, ms: median / p95 / max | 2772 / 3256 / 3345 (n=60) | 0.03 / 0.03 / 0.06 (n=300) |
| Flash / RAM, clean device build | +32 B / 0 B | - |

![Counting unsent Records over 64 slots](assets/operations/img/mirror_scan.png)

Findings:
- Without the mirror, one count of unsent Records reads 64 slots from flash and takes about 2.8 s.
  The shell thread did not respond during this time.
- Patch `0006` removes only the reads and keeps the mirror array, so the size table does not show the RAM of the mirror.
  The array has one small entry for each of the 64 slots.

Decision: Kept.

## O11: Can a flash page erase trip the watchdog?

- Status: Kept, device safety
- Date: 2026-12-08, 2026-12-10
- Code: the task watchdog in `safety/safety.c`, with `CONFIG_TASK_WDT_MIN_TIMEOUT=1000` and the default `CONFIG_TASK_WDT_HW_FALLBACK_DELAY=20`.
  The hardware watchdog therefore has a window of about 1020 ms, and the task watchdog feeds it from a timer about every 1000 ms.
- Setup: the bench above.
  Images: HEAD with patch `0003`, which adds `ob stall`.
- Method: `ob stall on` starts a `k_timer` that fires every 1 ms and keeps a histogram of the gaps between its interrupts.
  It ran during `ob store 300`.
  The host script counted the reboots in each store run.

| Run | Timer ticks | Longest gap | Gaps under 2 ms | Gaps 2 to 80 ms | Gaps of 80 ms or more |
|---|---|---|---|---|---|
| HEAD, run 2 | 60125 | 85.1 ms | 60117 | 0 | 7 |
| HEAD, run 3 | 60315 | 85.1 ms | 60308 | 0 | 6 |
| HEAD, 64 stale keys | 143316 | 85.1 ms | 143308 | 0 | 7 |

| Store run of 300 passes | Watchdog resets |
|---|---|
| Cache off, run 1 and run 2 | 0 and 1 |
| Cache on (HEAD), 4 runs | 0 |
| Sent flag as its own key (O3) | 3 |

![Interrupt gaps during Log writes](assets/operations/img/console_wdt_stall.png)

![A watchdog reset during a store run](assets/operations/img/console_wdt_reset.png)

Findings:
- About once every 40 to 50 Log write passes, no interrupt runs for 85 ms.
  This fits a flash page erase on the nRF52840, which halts the CPU, interrupts included.
- All other gaps are under 2 ms.
- An 85 ms halt is longer than the 20 ms between the feed and the hardware deadline.
  A halt that starts just before a feed can make the hardware watchdog expire.
  This is the likely cause of the 4 resets, but it was not proved with a trace.
- The device image has the same watchdog settings and the same flash driver.
  It writes less often than the bench, so a reset is less likely, but not impossible.
  A reset during a Log write may lose that write.

Proposal options, not built and not measured:
- Raise `CONFIG_TASK_WDT_HW_FALLBACK_DELAY` above the halt, for example to 200 ms.
  It is one Kconfig line, and the task watchdog channels keep their own timeouts.
- Turn on `CONFIG_SOC_FLASH_NRF_PARTIAL_ERASE`, which erases a page in slices of a few ms.
  Check first that it works with `CONFIG_SOC_FLASH_NRF_RADIO_SYNC_MPSL=y`.

### Measurement of 2026-12-10

- Code: branch `refactor/architecture-pass` at `f2c269f`, plus the patches `0001` to `0003` and `0007`, rebased onto it in a scratch worktree.
  The rebase needed two changes: the `main.c` loop of `0001` by hand, and `record_unsent()` renamed to `record_unsent_count()` in `obench.c`.
- Images: the sent-flag-as-its-own-key variant (`0007`), because it writes the most and gave the most resets on 2026-12-08.
  "Before" has the default `CONFIG_TASK_WDT_HW_FALLBACK_DELAY=20`.
  "After" is the same image with `CONFIG_TASK_WDT_HW_FALLBACK_DELAY=200`.
- Method: seven store runs of 300 passes on each image, with `ob stall on`.
  The host script counted the reboots, and each reboot logged `BOOT after watchdog reset`.

| Image | Store runs of 300 passes | Watchdog resets | Longest interrupt gap | Gaps of 80 ms or more, a run |
|---|---|---|---|---|
| Before, fallback delay 20 ms | 7 | 4 (0, 0, 2, 1, 0, 0, 1) | 85.1 ms | 6 or 7 |
| After, fallback delay 200 ms | 7 | 0 | 85.1 ms | 6 or 7 |

Findings:
- The 85 ms halts did not change, as expected: the change widens the hardware window and does not shorten the erase.
- With a window of 200 ms after the feed, no halt reached the hardware deadline.
- With 4 resets in 2100 passes before, 0 in 2100 passes has a chance of about 2 % if the change did nothing (Poisson, mean 4).

Decision: kept.
`prj.conf` sets `CONFIG_TASK_WDT_HW_FALLBACK_DELAY=200`.
The task watchdog channels keep their own timeouts (`DRIVE_WDT_MS` and the others).
Only a hang with interrupts locked now resets 180 ms later, after about 1200 ms in place of 1020 ms.
`CONFIG_SOC_FLASH_NRF_PARTIAL_ERASE` was not tried: one Kconfig line removes the resets, and partial erase changes the timing of every flash write.
The data is in `docs/assets/operations/data/o11/`.
Tracked in [#55](https://github.com/ramos-ahron/hydration-sensor/issues/55).

## O12: Is the app build or flash faster in Docker than on Windows?

- Status: Kept
- Date: 2026-12-08
- Code: the app build (`west build -b nrf52840dk/nrf52840 firmware`) and `west flash`.
- Setup: one Windows 11 laptop with 8 logical CPUs.
  Windows: NCS v3.2.4, toolchain `fd21892d0f` (Zephyr SDK 0.17.0), no ccache, a copy of `firmware/` in `C:\ncs\tmp\bt`.
  Docker: Docker Desktop on WSL 2 with 8 CPUs and 31 GiB, the `hs-ci` image of `ci/Dockerfile`, NCS in the `hs-ncs` volume.
  The source is either the read-only bind mount of the repo (`/src`) or a copy in the `hs-out` volume.
  Flash: nRF52840 DK, J-Link serial `1050221418`, sector erase, the settings partition stays.
- Method: [`build_time_host.sh`](assets/operations/scripts/build_time_host.sh) and [`build_time.sh`](assets/operations/scripts/build_time.sh) time each build from the start of `west build` to its exit.
  A pristine build is `-p always`: it deletes the build folder and runs CMake, devicetree, Kconfig and every compile again.
  A no-op build runs `west build` with no change.
  A one-file build runs `west build` after a `touch` of `src/ui/led.c`.
  [`flash_time.sh`](assets/operations/scripts/flash_time.sh) times `west flash` and `nrfjprog` on the same `merged.hex`.
  The raw times are in [`data/o12/times.csv`](assets/operations/data/o12/times.csv), the image sizes and hashes in [`images.csv`](assets/operations/data/o12/images.csv), and the ccache counts in [`ccache.txt`](assets/operations/data/o12/ccache.txt).
  The rows `nrfjprog_sectorerase_noverify`, `nrfjprog_memrd_connect`, `docker_run_true`, `docker_build_cached` and `linux_ps1_*` come from commands run by hand, which the assets README lists.

| Build | Windows | Docker, SDK 0.17.0 | Docker, SDK 0.17.4 |
|---|---|---|---|
| Pristine, source in a volume | - | 74.0, 63.1, 56.3 s | 49.9, 49.7, 49.9 s |
| Pristine, source on the bind mount | - | - | 61.8, 67.1, 57.0 s |
| Pristine, short Windows path | 130.4, 161.6, 154.9 s | - | - |
| Pristine, ccache warm | - | - | 53.9, 59.6 s (22.7 % hits) |
| No-op | 3.3, 2.7 s | - | 0.4 s (volume), 1.0 s (bind mount) |
| One file | 11.0 s | 4.4 s | 4.2 s |

| Extra cost of a Docker build from Windows | Time |
|---|---|
| `docker run --rm hs-ci true` | 1.4 to 1.5 s |
| `docker build --quiet` with a warm cache, which `ci/linux-docker.sh` runs each call | 2.3 to 2.6 s |

| Flash from Windows | Runs |
|---|---|
| `west flash` (nrfutil runner) | 25.4 (first run), 17.6, 17.5 s |
| `nrfjprog --program --sectorerase --verify`, then `--pinreset` | 17.7, 16.7, 17.0 s |
| `nrfjprog --program --sectorerase`, no verify | 13.6 s |
| `nrfjprog --memrd 0x0` (connect to the probe only) | 0.8, 0.8, 0.8 s |

Findings:
- A pristine build in Docker takes about 2.5 times less time than on Windows: median 63 s with SDK 0.17.0, against 155 s.
- A one-file build takes 4.4 s in Docker and 11.0 s on Windows.
  With the 3.9 s of container start and image check, the Docker build is about 8 s, so this gain is small.
- The Docker image used SDK 0.17.4, and its app image is 60 B smaller than the Windows image (314040 B against 314100 B of flash).
  With SDK 0.17.0 in Docker, `zephyr.bin` has the same SHA-256 as the Windows build.
  A Docker build script must pin SDK 0.17.0 to flash the same image as `verify.sh` builds.
- ccache gives no gain on a pristine build: the warm runs took 54 and 60 s, against 50 s without ccache.
  Only 22.7 % of the compiles were hits.
  The cause was not investigated.
- A pristine build from the bind mount takes about 12 s more than from a volume (median 61.8 s against 49.9 s).
  The likely cause is that the bind mount reads each source file through the Windows file system.
- The cause of the slow Windows build was not measured.
  Likely causes are the cost of process start on Windows and the scan of each new file by the virus scanner.
- Flashing takes about 17.5 s, and the connection to the probe takes 0.8 s of that.
  `--verify` and the separate `--pinreset` call add about 3.4 s together, from one run without both.
- Flashing from Docker was not measured.
  The container cannot see the J-Link without `usbipd-win`, which installs a USB driver on Windows, and it is not installed.
  The probe writes the same bytes over the same SWD link, so a gain is not expected, but this is not proved.

After: `ci/linux-docker.sh build` and `ci/flash.sh`, timed from Windows with the container start included.

| Step | Time |
|---|---|
| `ci/linux-docker.sh build -p always` | 66.6 s |
| `ci/linux-docker.sh build` after a `touch` of `src/ui/led.c` | 8.5 s |
| `ci/linux-docker.sh build` with no change | 8.3 s |
| `ci/flash.sh` with `nrfjprog` | 17.3 s |
| `ci/flash.sh` with `nrfutil`, one call | 13.9, 14.0 s |
| `ci/flash.sh` with `nrfutil`: program, enable the reset pin, pin reset | 14.6, 14.6, 14.6, 14.4 s |
| `ci/flash.sh --erase-all` with `nrfutil` | 7.8 s |
| `ci/flash.sh` with `nrfjprog`, also enabling the reset pin | 17.5 s |
| `ci/flash.sh --erase-all` with `nrfjprog`, also enabling the reset pin | 8.2 s |

- The `zephyr.bin` of `ci/linux-docker.sh build` has the same SHA-256 as the Windows build.
  The two `merged.hex` files differ only in line ends.
- The DK booted the flashed image: the shell showed the NCS v3.2.4 banner and `fsm: start -> BOOT`.
- The nRF Connect for VS Code extension cannot flash this build.
  `west flash -d` on a copy of the Docker build folder failed with `re-build ... failed`, because `west flash` rebuilds first and the folder holds Linux paths.

Proposal: add a `build` task to `ci/linux.sh` that builds the app with SDK 0.17.0 into the `hs-out` volume and copies `merged.hex` to the export folder.
Flash from Windows, as now.
This saves about 90 s for each pristine build, and about 3 s for each one-file build.
The `verify.sh` suites on the DK also build in Windows, but a build of those suites in Docker was not measured.
Decision: keep.
The build task and `ci/flash.sh` are built, and flashing stays on Windows.

## O13: How long do the Crash report and the Failure report block the state machine?

- Status: Measured
- Date: 2026-12-09
- Code: `crash_init()` in `state_boot_run()`, and `crash_failure_record()` in ERROR and FAULT (`crash/crash.c`, `fsm/state_boot.c`).
  Both run on the main thread, after `safety_init()` starts the watchdog.
- Setup: nRF52840 DK, J-Link `1050221418`, shell on `COM12` at 115200 baud.
  Bench image of `bb0f5f4` with patch `0009`, built with `ci/linux-docker.sh build` and flashed with `ci/flash.sh --bench` (sector erase, the settings partition stays).
  No BLE connection, no bonds.
- Method: patch `0009` reads `k_cycle_get_32()` before and after each call and logs the time.
  [`crash_time.sh`](assets/operations/scripts/crash_time.sh) runs 5 boots of each case:
  A, a pin reset with no report in RAM and none stored;
  B, `hs crash test panic` with no report stored;
  C, `hs crash test panic` with a Crash report already stored, so the device only counts the crash;
  D, `hs store fault 1` and `hs press short`, so the Log write fails and the state machine enters ERROR with a `WRITE_ERROR` Failure report.
  After each D run a pin reset boots the device with that Failure report stored.
  The capture is [`data/o13/console.txt`](assets/operations/data/o13/console.txt).

| Case | 5 runs | Median |
|---|---|---|
| A: `crash_init`, nothing waiting, nothing stored | 5.07, 5.07, 5.10, 5.10, 5.13 ms | 5.10 ms |
| D boot: `crash_init`, nothing waiting, a Failure report stored | 2.35, 2.47, 3.75, 5.16, 5.25 ms | 3.75 ms |
| B: `crash_init`, a Crash report to save | 31.2, 31.7, 32.5, 33.1, 136.3 ms | 32.5 ms |
| C: `crash_init`, a crash to count | 24.8, 26.1, 26.2, 115.5, 115.9 ms | 26.2 ms |
| D: `crash_failure_record`, all of it | 31.1, 31.1, 39.6, 122.0, 137.0 ms | 39.6 ms |
| D: the `log_flush()` part of it | 10.13, 10.19, 10.19, 10.19, 10.16 ms | 10.19 ms |

Findings:
- A normal boot spends about 2.3 to 5.3 ms in `crash_init()`.
  This time was not split further.
  The likely cause is the read of the two settings keys, but this is not proved.
- A boot after a crash spends about 25 to 33 ms, because it writes the report to flash.
- Entering ERROR or FAULT spends about 31 to 40 ms in `crash_failure_record()`.
  About 10 ms of that is `log_flush()`, which processes the waiting log messages first, so the ring has the lines that led to the error.
- 4 of the 15 saves took 115 to 137 ms.
  The extra time of about 90 to 105 ms fits a flash page erase, as in O11.
  The CPU stops during a page erase, so these saves have the same watchdog risk that O11 describes.
  No watchdog reset occurred in these 15 saves.
- All saves returned 0.

Proposal: none.
The cost occurs only after a crash or on entry to ERROR or FAULT, and these events are rare.
The page erase risk belongs to O11 and [#55](https://github.com/ramos-ahron/hydration-sensor/issues/55), and a fix there also covers these saves.
Decision: keep the design as built.
Measure again if the report gets larger or if the saves move to another thread.

## O14: Can `ci/verify.sh` and `ci/linux-docker.sh` start faster?

- Status: Kept
- Date: 2026-12-09
- Code: `ci/linux-docker.sh` (the `docker build` before each task) and the app build step of `ci/verify.sh`.
- Setup: the laptop and DK of O12 and O13, Docker Desktop 29.9.3 on WSL 2, the `hs-ci` image of `ci/Dockerfile`, NCS in the `hs-ncs` volume.
  The default image of `0b849b7` plus the change, with the suites on DK `1050221418`.
- Method: `time bash ci/linux-docker.sh build` after a build with no source change, 3 runs before and 5 after.
  `time docker build --quiet -t hs-ci ci` with a warm cache, 3 runs.
  The `verify.sh` step times are the `Seconds` column of its `summary.md`, one full run before and one after.
  The raw times are in [`data/o14/times.csv`](assets/operations/data/o14/times.csv).

| Metric | Before | After |
|---|---|---|
| `ci/linux-docker.sh build`, no source change | 3.9, 4.2, 4.0 s | 2.2, 2.6, 3.2, 2.1, 2.2 s |
| `docker build --quiet` with a warm cache, which `linux-docker.sh` ran on every call | 2.0, 1.9, 1.6 s | runs only when `ci/Dockerfile` changed |
| `ci/linux-docker.sh build` when the image label does not match, so the image is built again | - | 3.7 s |
| `verify.sh` app build, pristine | 225 s on Windows | 75 s in Docker |
| `verify.sh` suites on the DK (unchanged, for scale) | 573 s | 542 s |

Findings:
- `ci/Dockerfile` installs about 15 apt packages on a pinned Ubuntu image.
  The NCS workspace and the Zephyr SDK are in the `hs-ncs` volume, not in the image.
  A second, lighter image would not make a build faster: the time goes to the `docker build` check, the container start (1.4 s in O12) and the build itself.
  The Zephyr SDK binaries need glibc, so an Alpine image cannot run them.
- The `docker build --quiet` check took about 1.8 s of the 4.0 s of a build with no change.
  `ci/linux-docker.sh` (then `linux.ps1`) now labels the image with the SHA-256 of `ci/Dockerfile` (`hs.dockerfile`) and runs `docker build` only when the label differs.
  The Dockerfile has no `COPY`, so the image depends only on that file.
- Windows PowerShell 5.1 drops the inner double quotes of `--format '{{ index .Config.Labels "hs.dockerfile" }}'` when it starts `docker`, so the label never matched.
  The script, then `linux.ps1`, read `{{json .Config.Labels}}` and parsed the JSON instead.
  `ci/linux-docker.sh` runs in bash and reads the label with the index template.
- The app build in `verify.sh` took 225 s on Windows in this run, against 155 s median in O12.
  The cause of the difference was not measured.
- In Docker the same step took 75 s, with `-p always` so that CMake arguments from an earlier bench build do not stay in the cache.
- The Docker image was 319240 B of flash in this run and 319232 B in an earlier one on the same commit, while the Windows build was 319224 B.
  The likely cause is the version string, which names a dirty tree when the working tree has changes, but this is not proved.
- `kconfig_refs.py` cannot read the Linux paths in a Docker build folder.
  `ci/linux.sh build` now writes the app's symbols to `kconfig_symbols.txt` with `kconfig_refs.py --write-symbols`, and `verify.sh` passes the file with `--symbols`.
  The check found the same 23472 symbols as the Windows run before the change.

Proposal: build the app in Docker in `verify.sh`, and skip `docker build` when the label matches.
The suites still build on Windows, because twister flashes them from their build folders.
Decision: keep.
A full `verify.sh` run is about 2.5 minutes shorter, and every `ci/linux-docker.sh` task starts about 1.8 s sooner.

## O15: Which boot step sets the main thread's stack peak?

- Status: Measured
- Date: 2026-12-10
- Code: the main thread, which runs `state_machine_init()` and `state_boot_run()` (`fsm/state_boot.c`), then the state machine loop.
  `CONFIG_MAIN_STACK_SIZE` was the default 2048 B and was not set in `prj.conf`.
- Setup: nRF52840 DK, device image of branch `refactor/architecture-pass` at `5306fe9`, flashed with a sector erase.
  The Log held Records and the laptop was bonded.
- Method: a throwaway copy of the firmware printed `CONFIG_MAIN_STACK_SIZE` minus `k_thread_stack_space_get()` (the peak so far) before and after each init call in `state_boot_run()`.
  Three cold reboots with `kernel reboot cold`.
  Then two measurements, a long press and a short press, and an Uplink of 2 Records to the laptop, then `kernel thread stacks`.

| Point in BOOT | Peak stack use, three boots |
|---|---|
| Entry of `state_boot_run()` | 456, 456, 456 B |
| After `afe_init()`, `safety_init()` | 456, 456, 456 B |
| After `crash_init()` | 456, 920, 784 B |
| After `record_init()` | 824, 920, 824 B |
| After `ble_init()` | 984, 984, 984 B |
| After `sensor_init()`, end | 984, 984, 984 B |
| After measurements, pairing and an Uplink | 984 B (48 %) |

Findings:
- `ble_init()` sets the peak: `bt_enable()` and the load of the "bt" settings take the main thread to 984 B on every boot.
- `record_init()` (the "hs" settings load) and `crash_init()` come second, at up to 920 B; `crash_init()` varies with what it finds in flash.
- Normal use after boot adds nothing: the state machine handlers stay below the boot peak.
- 1064 B stay free.

Decision: keep 2048 B, and set `CONFIG_MAIN_STACK_SIZE=2048` in `prj.conf`, so the size no longer follows a default.
A change to `ble_init()`, `record_init()` or `crash_init()` can move the peak: compare `kernel thread stacks` after boot with 984 B.
Tracked in [#39](https://github.com/ramos-ahron/hydration-sensor/issues/39).
