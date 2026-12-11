---
name: dk-bench
description: Build, flash and test the firmware on the nRF52840 DK, drive the hs shell over the serial port, read the boot log, and use the laptop as the BLE central with ble_decode.py. Use when a change must run on the board, when ztest suites must run on Windows (native_sim does not run there), or when the user asks to flash, pair, or check Records on the device.
---

# Work with the DK

The board is an nRF52840 DK.
Its J-Link serial and its serial port come from `HS_DK_SERIAL` and `HS_DK_PORT`, or from `CLAUDE.local.md`.
Below, `<serial>` and `<port>` stand for them.

## One command

On Windows, from the repo root, run the app build, every suite on the DK and the format and comment checks with:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ci/verify.ps1
```

It finds the NCS version, the toolchain, the DK and its shell port by itself.
Run it in the background: a full run takes about 10 minutes.
Read `summary.md` in the work folder for the result.
For its options, what it finds, and the checks it does not run (build-configuration checks, harnesses, mutations, documents), read [verify.md](verify.md).
The sections below are the manual steps.

## Environment

- `west` needs the NCS v3.2.4 environment. On Windows, set it from the toolchain's `environment.json` and set `PYTHONHOME` to the toolchain's `opt\bin`, or the toolchain Python fails with "class must define a '_type_' attribute".
- On Windows, copy `firmware/` to a short path and build there, because the repo path breaks MAX_PATH ("opening dependency file ... .obj.d").
  Keep every output folder name short.
  Copy it again before each run, so the copy matches the working tree.
- Use clang-format 23.1.3, the version `.github/workflows/format.yml` pins. The toolchain's clang-format 17 cannot read `.clang-format`.

## Build

With Docker Desktop, build the app with `ci/linux-docker.sh` from the repo root in Git Bash, not with `west build`:

```bash
bash ci/linux-docker.sh build -p always
```

- It builds the working tree in the `hs-ci` container in about 67 s pristine and 8.5 s after a one-file edit, against 155 s and 11 s for `west build` on Windows (`docs/OPERATIONS.md` O12).
- It needs no copy to a short path and no toolchain environment.
  Its `zephyr.bin` is the same as a Windows build's.
- It copies `merged.hex`, `zephyr.elf` and `.config` to `C:\ncs\tmp\lx\app` (`HS_EXPORT`).
- Leave out `-p always` for an incremental build after a source edit.
- Bench build: `bash ci/linux-docker.sh build -p always -- -DEXTRA_CONF_FILE=prj_bench.conf`.
  The next build keeps the bench config until a `-p always` build without it.
- Without Docker, build on Windows from the short copy:

```bash
west build -p always -b nrf52840dk/nrf52840 <copy>/firmware -d <out>
```

- The build treats warnings as errors. The only accepted warning is the CMake note that `__ASSERT()` is enabled.
- Report FLASH and RAM from the build output.
- A change that claims "no behaviour change" compares images: equal `zephyr.bin` SHA-256 proves it; else `nm -S` shows which symbols changed size, and the report explains each one.
- Bench build: add `-- -DEXTRA_CONF_FILE=prj_bench.conf`. Never `-DFILE_SUFFIX=bench`.

## Suites on the DK

```bash
west twister -T <copy>/firmware/tests -p nrf52840dk/nrf52840 --device-testing --device-serial <port> --west-flash="--dev-id=<serial>,--pinreset" -O <out> --inline-logs
```

- `--pinreset` is required. The app's hardware watchdog survives the soft reset that `west flash` does, so without a pin reset the first suite is reset and its output spills into the next suites ("Testsuite mismatch", "RunID mismatch").
- Add `-s <scenario>` (for example `hs.uplink`) to run one suite.
- `tests/record` and `tests/uplink` write the settings partition, so `hs store stat` counters change after a run.
- `native_sim` is filtered out on Windows. CI and `bash ci/linux-docker.sh twister` (Docker) run it. Report it as passed only when one of them ran it.

## Flash

Flash the image of `ci/linux-docker.sh build` with `ci/flash.sh`:

```bash
bash ci/flash.sh
```

- It finds the nRF52840 DK (or uses `HS_DK_SERIAL`), programs with a sector erase and a read-back verify, enables the reset pin, and does a pin reset.
  It takes about 14.5 s with `nrfutil` and 17.5 s with `nrfjprog` (`docs/OPERATIONS.md` O12).
- It uses the `nrfutil` of an installed nRF Connect toolchain, and `nrfjprog` when there is none.
- It refuses a bench image unless you pass `--bench`.
- The sector erase keeps the settings partition, so the bonds and the Log survive.
- `bash ci/flash.sh --erase-all` erases the whole chip first, including UICR.
  It removes the bonds and the Log.
  Ask first, and say so in the report.
  The laptop then keeps a stale bond: forget "Hydration" in the Bluetooth settings and pair again.
- To flash a `west build` output instead, use `.\ci\flash.ps1 -Build <out>`.
  Without `ci/flash.ps1`: `nrfjprog --program <out>/merged.hex --sectorerase --verify -r -s <serial>`.
- A "watchdog reset" warning on the first boot after that `nrfjprog -r` flash is expected.
  `nrfjprog --pinreset -s <serial>` clears it.
  `ci/flash.sh` ends with a pin reset, so its image boots without it.
- `-256` errors from J-Link in `nrfjprog` output are harmless when the verify passed and the board boots.
- Leave the default app flashed when you finish.

## Drive the shell

The tools environment has no pyserial. On Windows, use PowerShell:

```powershell
$p = New-Object System.IO.Ports.SerialPort $env:HS_DK_PORT,115200
$p.ReadTimeout = 500; $p.Open()
$p.ReadExisting() | Out-Null
$p.Write("hs store stat`r`n"); Start-Sleep 1
$p.ReadExisting()
$p.Close()
```

- Run `nrfjprog --reset -s <serial>` while the port is open to capture the boot log with the state transitions.
- The commands are in `firmware/README.md` ("Shell"). Overrides (`hs batt <mv>`, `hs vbus 0|1`, `hs store fault 1`) need the bench build. Set each one back to `auto` or `0` when you finish.
- A sleeping board needs one `hs press short` to wake and a second about 1.5 s later to measure.
- The DK has no accelerometer, so `hs ctx` reads motion as `rc=-19`.

## The laptop as BLE central

Follow "Live test with a laptop as the central" in `firmware/README.md`:

```bash
cd firmware/tools
uv run ble_decode.py --count 3
```

- The board advertises only while awake. Wake it with `hs press short` just before the decoder starts.
- `hs press long` opens the pairing window. Without a bond, the board does not advertise in IDLE.
- Check what the decoder printed against the device log and `hs store stat` (`unsent`).
- Switching the laptop's Bluetooth radio off cuts every Bluetooth device. Ask the user each time.

## Report

List each command with its result and numbers. Say what ran on the DK, what ran only on the host, and what did not run.
