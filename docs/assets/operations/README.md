# Benchmark assets for OPERATIONS.md

This folder holds the evidence for the numbers in [`docs/OPERATIONS.md`](../../OPERATIONS.md).
It has the patches that make the bench images, the scripts that drive the DK, the raw captures, and the charts.
Every number in `results.md` comes from a file in `data/`, through `scripts/analyze.py`.

## What is here

| Path | Contents |
|---|---|
| `patches/0001` to `0003` | The bench instrument on top of the repo HEAD (`260ce09`): the `ob` shell commands, the bench confs, and the interrupt stall probe. |
| `patches/0004` to `0008` | One "before" or "after" variant each. Each applies on top of `0001` and `0002`. |
| `scripts/prepare.sh` | Makes the source trees for the bench and size builds in a short work folder. |
| `scripts/build.sh`, `scripts/build_all.sh` | Build every bench image and the size table. |
| `scripts/flash.sh` | Flashes one image and resets the DK. |
| `scripts/obench_host.py` | Drives the `ob` shell commands over the serial port and writes the captures. |
| `scripts/drain.sh` | Builds a backlog of Records and lets the laptop drain it over BLE. |
| `scripts/analyze.py` | Reads `data/` and writes `results.md` and the charts in `img/`. |
| `scripts/build_time_host.sh`, `scripts/build_time.sh` | Time pristine, no-op and one-file app builds on the Windows host and in the `hs-ci` container (O12). |
| `scripts/flash_time.sh` | Times `west flash` and `nrfjprog` on the DK (O12). |
| `scripts/console.py` | Renders parts of the serial captures as images in `img/`. |
| `patches/0009` | The O13 timing probe in BOOT and in `crash_failure_record()`. It applies on `bb0f5f4` without the other patches. |
| `scripts/crash_time.sh`, `scripts/crash_time.py` | Drive the boots, crashes and Failure reports of O13 over the serial port. |
| `data/o13/console.txt` | The serial capture of O13. |
| `data/o14/times.csv` | The times of O14, one row a run, taken with the PowerShell scripts that `ci/linux-docker.sh` and `ci/verify.sh` replaced. |
| `data/o12/` | The build and flash times of O12 (`times.csv`, one row a run), the image sizes and hashes (`images.csv`) and the ccache counts (`ccache.txt`). |
| `data/` | The raw captures (`*.raw.log`), the parsed rows (`*.dump.txt`), and the size table. |
| `results.md` | All the tables, generated. |
| `img/` | The charts and console images that OPERATIONS.md links. |

The patches touch only a scratch copy of `firmware/`.
The repo firmware has no bench instrument in it.

## The bench instrument

Patch `0001` adds the `ob` shell command group, behind `CONFIG_BENCH_HOOKS`.
The state machine, the pipeline and the Log record their timings into RAM tables, and `ob dump` prints them.

| Command | What it does |
|---|---|
| `ob store <n>` | Calls `record_put()`, `record_mark_sent()`, `record_unsent()` and `record_next_unsent()` `n` times on the shell thread, and times each call. |
| `ob work <sweep_ms> <math_ms>` | Sets a synthetic sweep and synthetic math, so the DK needs no AFE. |
| `ob meas <count> <interval_ms>` | Starts `count` measurements, one every `interval_ms`. |
| `ob probe <ms\|0>` | Posts a probe event to the state machine from a `k_timer` and records how long each one waits in the queue. |
| `ob trace <on\|off>` | Records the `T` rows for each state machine event. |
| `ob accel <0\|1>` | Turns on a fake accelerometer, so the sensor thread runs its full sampling path on the DK. |
| `ob log <period_ms> <count>` | Logs `count` numbered lines, one every `period_ms`. |
| `ob res` | Prints the result of the last `ob log`: the CPU busy time and the cost of each `LOG_INF` call. |
| `ob stall <on\|off\|show>` | Starts a 1 ms `k_timer`, keeps a histogram of the gaps between its interrupts, and prints it. |
| `ob dump` | Prints the recorded rows: `T` for a state machine event, `S` for a Log call, `M` for a measurement. |
| `ob status` | Shows whether a bench run is still busy. |

The dump rows have these fields:

- `T t_ms event from to wait_us handle_us`: one state machine event, its wait in the queue and its handler time.
- `S i put mark unsent next rc_put rc_mark rc_next`: one `ob store` pass, the four call times in microseconds and the return codes.
- `M i samples`: one measurement and the number of motion samples taken during it.

Patch `0002` adds the bench confs.
`bench.conf` turns on the bench hooks, the timer measurement mode, thread runtime stats and timing functions, and sets a 3072 B shell stack.
The other confs are `cache_off.conf`, `cache_256.conf`, `log_immediate.conf`, `log_rtt.conf` and `log_buf4k.conf`.

## Setup

- nRF52840 DK, J-Link serial `1050221418`, shell UART on `COM12` at 115200 baud.
  `flash.sh` takes another board from `HS_DK_SERIAL`, and `obench_host.py --port` takes another port.
- NCS v3.2.4.
  `build.sh`, `build_time_host.sh` and `flash_time.sh` source the bash script that `HS_NCS_ENV` names.
  The script must put the toolchain folders on `PATH`, set `PYTHONPATH`, `PYTHONHOME`, `NRFUTIL_HOME`, `ZEPHYR_TOOLCHAIN_VARIANT` and `ZEPHYR_SDK_INSTALL_DIR`, and change to the NCS folder.
  The toolchain's `environment.json` lists the values; for toolchain `fd21892d0f` on Windows:

  ```bash
  t=C:/ncs/toolchains/fd21892d0f
  export PATH="$t:$t/mingw64/bin:$t/bin:$t/opt/bin:$t/opt/bin/Scripts:$t/opt/nanopb/generator-bin:$t/nrfutil/bin:$t/opt/zephyr-sdk/arm-zephyr-eabi/bin:$t/opt/zephyr-sdk/riscv64-zephyr-elf/bin:$PATH"
  export PYTHONPATH="$t/opt/bin;$t/opt/bin/Lib;$t/opt/bin/Lib/site-packages"
  export PYTHONHOME="$t/opt/bin"
  export NRFUTIL_HOME="$t/nrfutil/home"
  export ZEPHYR_TOOLCHAIN_VARIANT=zephyr
  export ZEPHYR_SDK_INSTALL_DIR="$t/opt/zephyr-sdk"
  cd C:/ncs/v3.2.4 || return 1
  ```
- Build from a short path (for example `C:/ncs/tmp/ob`), because the repo path is too long for Windows.
- `uv`, `nrfjprog` and, for RTT only, SEGGER J-Link V8.76.
- For the BLE drains: the laptop is the central and is already bonded to the DK (`firmware/tools/ble_decode.py`).

`flash.sh` does a sector erase.
It erases only the sectors that the image uses, so the settings partition keeps the Log and the bond.
Each OPERATIONS.md entry says which state the Log was in.

## Steps

Run the commands from this folder (`docs/assets/operations`) in Git Bash, unless the step says otherwise.
Set a short name for the host script first:

```bash
S="uv run --quiet --no-project --with pyserial python scripts/obench_host.py"
```

### 1. Make the source trees

```bash
bash scripts/prepare.sh C:/ncs/tmp/ob
```

This makes these trees:

- `head`: patches 0001 to 0003.
- One tree for each variant: patches 0001, 0002 and the variant.
- `fp/`: the trees for the size table, with no bench instrument.
  They are the device image with only the variant change, and the parent and the commit of `e986465` and `b297be2`.

### 2. Build

```bash
HS_NCS_ENV=C:/ncs/tmp/env.sh bash scripts/build_all.sh C:/ncs/tmp/ob
```

This builds the bench images `b_<name>` and writes the size table to `C:/ncs/tmp/ob/footprint.csv`.
Copy that file to `data/footprint.csv` when you want `analyze.py` to use it.

### 3. Log write time and interrupt stalls (O1, O3, watchdog)

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_head/merged.hex
$S store --n 300 --stall --out data/store/head
bash scripts/flash.sh C:/ncs/tmp/ob/b_cache_off/merged.hex
$S store --n 300 --out data/store/cache_off_run2
bash scripts/flash.sh C:/ncs/tmp/ob/b_sent_key/merged.hex
$S store --n 300 --out data/store/sent_key
```

`store` runs in chunks of 50 passes.
When the DK reboots in the middle of a chunk, the script counts the reset, waits for the shell, and goes on.
The dump header line records the number of resets: `DUMP store=<n> resets=<n> chunk=<n>`.
For the RAM mirror comparison, the no-mirror image ran 60 passes in chunks of 20, because each pass takes about 22 s:

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_no_mirror/merged.hex
$S store --n 60 --chunk 20 --out data/store/no_mirror
```

The `sent_key` image writes 64 new settings keys (`hs/s/0` to `hs/s/63`) that the other images do not use.
Step 8 removes them.
Run it before you measure another image after `sent_key`.

### 4. Pipeline work queue

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_pipeline_inline/merged.hex
$S meas --count 20 --interval 500 --sweep 1000 --math 200 --probe 150 --out data/pipeline/inline
bash scripts/flash.sh C:/ncs/tmp/ob/b_head/merged.hex
$S meas --count 20 --interval 500 --sweep 1000 --math 200 --probe 150 --out data/pipeline/head
```

With `--probe 50`, the inline image fills the event queue and the state machine stays in MEASURING.
`data/pipeline/inline_probe50_stuck.raw.log` is that run.

### 5. Storage work queue (O2)

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_head/merged.hex
$S meas --count 150 --interval 300 --sweep 100 --probe 100 --out data/storeq/head
bash scripts/flash.sh C:/ncs/tmp/ob/b_store_queue/merged.hex
$S meas --count 150 --interval 300 --sweep 100 --probe 100 --out data/storeq/store_queue
```

### 6. Motion sampling

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_motion_after/merged.hex
$S meas --count 20 --interval 500 --sweep 1000 --accel 1 --out data/motion/after_sweep1000
$S meas --count 20 --interval 500 --sweep 200 --accel 1 --out data/motion/after_sweep200
bash scripts/flash.sh C:/ncs/tmp/ob/b_head/merged.hex
$S meas --count 20 --interval 500 --sweep 1000 --accel 1 --out data/motion/head_sweep1000
$S meas --count 20 --interval 500 --sweep 200 --accel 1 --out data/motion/head_sweep200
$S meas --count 5 --interval 300 --sweep 1000 --accel 1 --out data/o6/fake_accel_meas
$S shell "kernel thread list" --out data/o6/fake_accel_threads --wait 2
```

### 7. Logging (O5, O7)

```bash
for img in log_imm:uart_immediate head:uart_deferred; do
    bash scripts/flash.sh C:/ncs/tmp/ob/b_${img%%:*}/merged.hex
    for p in 20 10 5 2 0; do
        $S log --period $p --count 300 --reps 2 --out data/log/${img#*:}_p$p
    done
done
```

The captures in `data/log` used 2 repeats at 20 ms, 2 or 3 at 10 ms, and 1 at the other periods.
For RTT, flash `b_log_rtt`, then start the J-Link GDB server in a second shell, and give its RTT port to the script:

```bash
"/c/Program Files/SEGGER/JLink_V876/JLinkGDBServerCL.exe" -device nRF52840_xxAA -if SWD -speed 4000 -select USB=1050221418 -nohalt -noir -noreset -RTTTelnetPort 19021 -port 2331 -swoport 2332 -telnetport 2333 -silent
```

```bash
for p in 20 10 5 2 0; do $S log --rtt --period $p --count 300 --reps 2 --out data/log/rtt_deferred_p$p; done
```

### 8. Remove the keys of the sent-key prototype

```bash
bash scripts/flash.sh C:/ncs/tmp/ob/b_settings_shell/merged.hex
$S shell "settings list hs" --out data/cleanup/settings_before --wait 2
cmds=(); for i in $(seq 0 63); do cmds+=("settings delete hs/s/$i"); done
$S shell "${cmds[@]}" --out data/cleanup/settings_delete --wait 0.3
$S shell "settings list hs" --out data/cleanup/settings_after --wait 2
```

The captures show 64 `hs/s/` keys before and 0 after.
The Log Records and the bond stay.

### 9. Uplink backlog drain (O4, O3)

The laptop must be bonded and in range, and `ble_decode.py` must be able to connect.

```bash
bash scripts/drain.sh C:/ncs/tmp/ob/b_head/merged.hex head_run3 64
bash scripts/drain.sh C:/ncs/tmp/ob/b_log_buf4k/merged.hex buf4k 64
bash scripts/drain.sh C:/ncs/tmp/ob/b_sent_key/merged.hex sent_key 64
```

`drain.sh` does these steps:

1. Flashes the image.
2. Stores 64 Records with `ob meas`, while no central is connected.
3. Takes `kernel thread list` before the drain.
4. Captures the serial log while `ble_decode.py --count 64` takes the backlog.
5. Takes `kernel thread list` after the drain.

### 10. Tables and images

```bash
uv run --quiet --no-project --with matplotlib python scripts/analyze.py
uv run --quiet --no-project --with matplotlib python scripts/console.py
```

### 11. Build and flash time (O12)

On Windows, from the repo root in Git Bash, with Docker Desktop running, the DK connected and `HS_NCS_ENV` exported (see Setup).
The host scripts work in `C:/ncs/tmp/bt`; set `HS_BT_WORK` to use another folder.

```bash
export HS_NCS_ENV=C:/ncs/tmp/env.sh
```

Then:

```bash
bash docs/assets/operations/scripts/build_time_host.sh "$PWD"
MSYS_NO_PATHCONV=1 docker run --rm -v "$(pwd -W):/src:ro" -v hs-ncs:/ncs -v hs-out:/out -v "$(pwd -W)/docs/assets/operations/scripts:/s:ro" hs-ci bash /s/build_time.sh
bash docs/assets/operations/scripts/flash_time.sh
```

These rows of `data/o12/times.csv` came from commands run by hand in Git Bash, each timed with `time` (`TIMEFORMAT=%R`).
The row names keep the names of the PowerShell scripts that took the times; the commands are the equivalents of today's scripts:

| Rows | Command |
|---|---|
| `nrfjprog_sectorerase_noverify` | `time nrfjprog -f NRF52 --snr <serial> --program <build>/merged.hex --sectorerase`, no reset inside the timing |
| `nrfjprog_memrd_connect` | `time nrfjprog -f NRF52 --snr <serial> --memrd 0x0` |
| `docker_run_true` | `time docker run --rm -v hs-ncs:/ncs -v hs-out:/out hs-ci true` |
| `docker_build_cached` | `time docker build --quiet -t hs-ci ci` |
| `linux_ps1_build_*` | `time bash ci/linux-docker.sh build -p always`, then the same without `-p always` after a `touch` of `src/ui/led.c`, then with no change |
| `flash_ps1` | `time bash ci/flash.sh` with `nrfjprog`, before the script switched to `nrfutil` |
| `flash_ps1_nrfutil` | `time bash ci/flash.sh` with the toolchain `nrfutil`, as one `device program` call with a pin reset |
| `flash_ps1_nrfutil_3step`, `flash_ps1_nrfutil_eraseall` | `time bash ci/flash.sh` and `time bash ci/flash.sh --erase-all`: `device program`, `device pinreset-enable`, `device reset --reset-kind RESET_PIN` |
| `flash_ps1_nrfjprog_*` | The same with `HS_NCS_ROOT` set to an empty folder, so `ci/flash.sh` uses `nrfjprog` (`--sectorerase` or `--chiperase`, `--pinresetenable`, `--pinreset`) |

### 12. Crash report and Failure report time (O13)

The probe is patch `0009`, on the commit that the O13 entry names.
It logs the time of `crash_init()` in BOOT, and the time of `log_flush()` and of all of `crash_failure_record()`.

The tree is the O13 commit with today's `ci/linux-docker.sh`, `ci/flash.sh` and `ci/tools` added, because the `ci/` scripts of that commit were PowerShell.
Its own `ci/linux.sh` and `ci/Dockerfile` stay, so the build is the one of that commit.
Run these from the repo root in Git Bash:

```bash
repo=$PWD
mkdir -p /c/ncs/tmp/o13
git archive bb0f5f4 firmware ci .github | tar -x -C /c/ncs/tmp/o13
git archive HEAD ci/linux-docker.sh ci/flash.sh ci/tools analysis pyproject.toml uv.lock | tar -x -C /c/ncs/tmp/o13
cd /c/ncs/tmp/o13
git apply -p0 "$repo/docs/assets/operations/patches/0009-Crash-report-timing-probe.patch"
bash ci/linux-docker.sh build -p always -- -DEXTRA_CONF_FILE=prj_bench.conf
bash ci/flash.sh --bench
cd "$repo"
```

Then run the capture from the current checkout:

```bash
bash docs/assets/operations/scripts/crash_time.sh
```

`--port`, `--serial`, `--out` and `--runs` change the port (default `COM12`), the DK serial (default `HS_DK_SERIAL` or `1050221418`), the capture file and the runs of each case (default 5).
The script writes `data/o13/console.txt`.
The committed copy has the terminal colour codes removed.
Take the numbers from the lines that start with `probe`.

### 13. Docker start and the verify app build (O14)

Run each command from the repo root in Git Bash after a `bash ci/linux-docker.sh build` with no source change since.

```bash
TIMEFORMAT=%R
for i in 1 2 3 4 5; do time bash ci/linux-docker.sh build > /dev/null 2>&1; done
for i in 1 2 3; do time docker build --quiet -t hs-ci ci > /dev/null 2>&1; done
bash ci/verify.sh
```

Take the app build and suite times from the `Seconds` column of `summary.md` in the work folder.

## Known limits

- The probe event comes from a `k_timer` interrupt.
  A flash page erase halts the CPU, so it delays the probe timer too.
  The probe wait does not show a CPU halt.
  The stall probe in step 3 shows it.
- `k_cycle_get_32()` counts the 32768 Hz RTC, so a time stamp has a resolution of 30.5 µs.
  The `LOG_INF` call time uses the DWT cycle counter.
- The DK has no AFE and no accelerometer.
  The sweep and the math are synthetic loads, and `ob accel 1` is a fake driver.
  The O6 stack number is a lower bound for a real driver.
- The variant images do not have the stall probe (patch `0003`).
  The probe does nothing until `ob stall on`.
- Patch `0007` (sent flag as its own key) is a timing prototype.
  It does not restore the sent flags at boot.
