# Firmware

## Setup

1. Clone the repository
2. Open **nRF Connect for Desktop** → **Open an existing application**
3. Go to **Applications** → **Add build configuration**
4. Go to **Actions** → **Flash the device**.
   Do not use **Erase and flash**.
   A plain flash keeps the bonds and the stored records.
   An erase removes both, and then the laptop must pair again (see [Bonds](#bonds)).
5. Go to **Connected devices** → **Connect to serial port** → set baud rate to `115200`

## Shell

The UART console has a shell. Every command starts with `hs`.

| Command                                              | What it does                                                                                                                              |
| ---------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------- |
| `hs press <short\|long>`                             | Injects a button press.                                                                                                                   |
| `hs led`                                             | Prints the color the LED is driving right now.                                                                                            |
| `hs batt [<mv>\|auto]`                               | Shows the battery reading. The argument overrides it and needs the [bench build](#bench-build).                                           |
| `hs vbus [0\|1\|auto]`                               | Shows charger detection. The argument overrides it and needs the [bench build](#bench-build).                                             |
| `hs store list [n]`, `stat`, `clear`, `fault <0\|1>` | Shows records as hex, shows counters, erases the log, or fails all writes until `fault 0`. `fault` needs the [bench build](#bench-build). |
| `hs crash show`, `dump`, `clear`, `test <panic\|fault\|assert>` | Prints the [Crash report and the Failure report](#crash-report-and-failure-report), prints them as hex, or deletes them. `test` causes a fatal error and needs the [bench build](#bench-build). |
| `hs ble stat`, `hs ble unpair`                       | Shows the link state, or removes the bond.                                                                                                |
| `hs ctx`                                             | Reads the accelerometer and the temperature sensor. Prints motion rc=-16 (busy) while a measurement samples.                              |

## LED

Each state sets the LED when the board enters it.
When two requests are active, the higher priority shows (`led_prio_e` in `src/ui/led.h`).

| State or event                               | LED                                                |
| -------------------------------------------- | -------------------------------------------------- |
| BOOT                                         | White, steady                                      |
| FAULT (init failed)                          | Red, FAST                                          |
| IDLE                                         | Off                                                |
| MEASURING                                    | Magenta, SLOW                                      |
| PROCESSING                                   | Magenta, FAST                                      |
| ERROR after a sensor fault                   | Red, SLOW                                          |
| ERROR after a Log write error                | Yellow, SLOW                                       |
| PAIRING                                      | Blue, SLOW                                         |
| A laptop connects                            | Blue, three flashes                                |
| SLEEP                                        | White, one flash every 4 s                         |
| SHUTDOWN                                     | Off                                                |
| A short press that SHUTDOWN refuses          | Red, FAST for 2 s                                  |
| LOW battery (not in BOOT, SLEEP or SHUTDOWN) | Yellow, one flash every 5 s, under the state's LED |

After a shutdown from FAULT, the LED stays off and the board does not restart by itself, also when the cell has recovered.
Only a short press brings it back.
A dark board is not always a dead board: press the button once.
IDLE does not show a hydration result yet, because `bioz_score()` is a stub.

## Bonds

The board pairs only while the pairing window is open (long press, blue SLOW).
Pairing uses Just Works, so there is no PIN.

After pairing, the board and the laptop each keep a bond.
The board keeps one bond.
When a second laptop pairs, it replaces the bond of the first laptop.
The board stores its bond in the settings partition at the end of flash.
A plain flash and a reset keep that partition.

If one side loses its bond, the two sides no longer share a key:

| Side that lost the bond                 | Symptom                                                                        | Recovery                                                                                                                                            |
| --------------------------------------- | ------------------------------------------------------------------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------- |
| Board (erase, `hs ble unpair`)          | The decoder reports `connect failed (Could not start notify ... Unreachable)`. | The decoder removes the laptop bond. Long-press again, because the failed connection closed the first window.                                       |
| Laptop ("Hydration" removed in Windows) | The board logs `Pairing refused: window closed`.                               | Long-press. The board replaces its old bond for that laptop (`CONFIG_BT_SMP_ALLOW_UNAUTH_OVERWRITE`).                                               |

The decoder tries a failed connection up to 3 times, while the board still advertises.
It removes the laptop bond only when the last error is the one in the first row.
It keeps the bond for any other error, such as a timeout, a reset, or a board that went to SLEEP.

The record CCC is the setting that turns on notifications for the record characteristic.
The board sends records only after the central writes the record CCC on the current link.
A CCC that the board restores from the bond does not count.
Thus a central must subscribe again on every connection.

Notifications have no acknowledgement.
The board marks a record as sent when the BLE stack sends it.
If no app on the central listens at that time, the record is lost.
If the board cannot mark a record as sent, it sends the record again.
After 3 failed marks of one record on one link, it goes on to the next record, and it tries that record again on the next link.

## BLE packet

Version 3, 18 bytes, little-endian. `src/ble/packet.h` is the source of truth.

| Offset | Field          | Type | Notes                                       |
| -----: | -------------- | ---- | ------------------------------------------- |
|      0 | `version`      | u8   | 3                                           |
|      1 | `session_id`   | u16  | Boot counter                                |
|      3 | `timestamp_s`  | u32  | Seconds since boot                          |
|      7 | `sequence`     | u16  | Record ID from the store. Wraps at 65536    |
|      9 | `temp_centi_c` | i16  | Fixture temperature in 0.01 C               |
|     11 | `a_rms_mm_s2`  | i16  | Motion in mm/s^2                            |
|     13 | `battery_mv`   | i16  | Battery voltage in mV                       |
|     15 | `reject`       | u8   | Reject reason. 0 means accepted             |
|     16 | `record_crc16` | u16  | CRC-16/CCITT-FALSE over bytes 0 to 15       |

INT16_MIN in an i16 field means that the value is not available.

### Fragments

Each notification carries one fragment: a 6-byte header, then packet bytes. At the default ATT
MTU of 23 bytes, a notification holds 20 bytes. Thus the 18-byte packet goes in 2 fragments: 20 bytes
(14 packet bytes) and 10 bytes (4 packet bytes).

```text
byte   0      1      2      3      4        5        6 ...
     +------+------+------+------+--------+--------+--------------+
     |  session_id |   sequence  | index  | count  | packet bytes |
     +------+------+------+------+--------+--------+--------------+
```

### Decoder

`tools/ble_decode.py` reads the field table and version from `src/ble/packet.h`, so it matches the firmware in the same checkout. Only the live mode needs bleak.

```bash
python firmware/tools/ble_decode.py --selftest
```

```bash
python firmware/tools/ble_decode.py --hex <record hex from "hs store list">
```

```bash
python firmware/tools/ble_decode.py --count 20
```

### Live test with a laptop as the central

The laptop connects, pairs, subscribes, and prints each record that the board sends.

1. Wake the board and open the pairing window: `hs press short`, then `hs press long` (or a long press on the button).
   The board logs `Advertising open for pairing`.
   The window stays open for `CONFIG_PAIRING_TIMEOUT_S` (default 60 s).
2. In that window, start the decoder from `firmware/tools`:

   ```bash
   uv run ble_decode.py --count 5
   ```

   The decoder prints `connected, MTU <n>`, and the board logs `Pairing complete, new bond stored` and `Notifications on`.
3. Send `hs press short` once for each record.
   The decoder prints one `#<n>` line per record.
   `hs store list` on the board shows the same hex, with `sent=1`.

Notes:

- While a laptop is connected, the board stays awake until the Uplink has sent every good unsent Record, or until the Uplink makes no progress (no Record sent or stored) for one `SLEEP_GUARD_MS` period.
  Then, when the board is not pairing or measuring, it goes to sleep within `SLEEP_GUARD_MS` (10 s) and drops the link, also while the laptop stays connected.
  After a stored measurement, the first sleep check comes 20 s later.
  Send the next press before that.
- Do not send `hs press short` while the pairing window is open and nothing is connected.
  It closes the window.
- If the decoder reports `connect failed (Could not start notify ... Unreachable)`, the board lost its bond (see [Bonds](#bonds)).
  The decoder removes the laptop bond and tries again for 60 s.
  Long-press again in that time, because the failed connection closed the first window.
  If the board connects but does not pair, long-press again.
  If that also fails, remove "Hydration" in the Windows Bluetooth settings, run `hs ble unpair`, and start again.
- The board keeps the bond.
  Run `hs ble unpair` to remove it.
  A laptop with a bond can connect again without a pairing window.
  In IDLE with no link the board advertises to its bonded laptop only, and that laptop connects without a pairing window.
  Without a bond, IDLE does not advertise.
- A long press in IDLE while a laptop is connected drops the link and opens the pairing window.
  A long press in MEASURING, PROCESSING or ERROR does nothing.
- At the default MTU of 23 a record takes 2 fragments.
  Windows usually negotiates a larger MTU (65 in testing), so the 18-byte record goes in 1 fragment.

## Measurement lockout and reject reasons

The board does not drive the electrodes while charger power is present (VBUS).
When a measurement starts, the board reads the VBUS detect bit of the nRF52840.
If VBUS is present, the board skips the measurement and stores a Record with reject reason 1.
`CONFIG_BENCH_ALLOW_USB` turns this lockout off.
It depends on `CONFIG_BENCH_HOOKS`, so only a bench build (`prj_bench.conf`) can turn it on.
It is `n` in `prj.conf`.
`hs vbus` prints `vbus present`, the override, and `bench_allow`, the value of `CONFIG_BENCH_ALLOW_USB`.

Every Record has a reject reason in the `reject` byte of the [BLE packet](#ble-packet).
The names below are the ones in `src/pipeline/pipeline.h`:

| Value | Name                       | Meaning                                                                                                      | Shown as                            |
| ----: | -------------------------- | ------------------------------------------------------------------------------------------------------------ | ----------------------------------- |
|     0 | `PIPELINE_REJECT_NONE`     | Accepted. The measurement and the computation worked.                                                        | No result color in this build.      |
|     1 | `PIPELINE_REJECT_CHARGING` | The VBUS lockout stopped the measurement. The AFE did not run, and the computation is skipped.               | No error LED. The Record is stored. |
|     2 | `PIPELINE_REJECT_AFE`      | The AFE measurement failed, or the board did not drive the AFE because the drive watchdog is unavailable.    | Red SLOW (ERROR)                    |
|     3 | `PIPELINE_REJECT_MATH`     | A computation step (`bioz_calibrate`, `bioz_fit`, `bioz_quality`, `bioz_score`) failed.                      | No error LED. The Record is stored. |
|     4 | `PIPELINE_REJECT_MOTION`   | The board moved during the sweep: `a_rms_mm_s2` is above `MOTION_REJECT_MM_S2`. The computation is skipped. | No error LED. The Record is stored. |

A rejected result is stored and sent like any other Record.
A motion or math Reject keeps its temperature, `a_rms_mm_s2` and battery values; a charging or AFE Reject has none.
The sensor thread samples the accelerometer every `ACCEL_SAMPLE_PERIOD_MS` for the whole sweep, for at least `ACCEL_WINDOW_SAMPLES` and at most `ACCEL_MAX_SAMPLES` samples.
With no accelerometer reading (none fitted, or a stuck sensor), `a_rms_mm_s2` is n/a and the Record is not a motion Reject.
`MOTION_REJECT_MM_S2` in `src/hs/thresholds.h` is a placeholder until it is tuned on the bench.
Reject reason 2 has two causes, and the packet does not tell them apart.
The log tells them apart: the second cause logs `drive refused: watchdog unavailable`.

## Crash report and Failure report

The board keeps two reports in the settings partition, apart from the Log.
The Uplink does not send them.

| Report         | Written when                                                    | Kept                                                                   |
| -------------- | --------------------------------------------------------------- | ---------------------------------------------------------------------- |
| Crash report   | The board resets after a fatal error, a watchdog reset or a CPU lockup. | The first one, until `hs crash clear`. Later crashes increase `later crashes` and set `latest`. |
| Failure report | The board enters ERROR (`SENSOR_FAULT`, `WRITE_ERROR`) or FAULT (`INIT_FAIL`). | The latest one. |

A fatal error is a CPU fault, a stack overflow, `k_panic()` or a failed `__ASSERT`.
The fault handler saves the PC, LR, xPSR, SP, the thread name and 64 bytes of the thread's stack to RAM first.
Then it flushes the log and saves the last 1 KB of log text, and resets the board at once.
The log text holds Zephyr's fault dump, for example `Precise data bus error` and `BFAR Address`.
A fault in an interrupt has no SP and no stack in the report.
A Crash report has no uptime; the log text has the timestamps.
The next boot copies the report from RAM to flash.
A watchdog reset or a CPU lockup gives a report with the reset reason and the log text that was in RAM, with the lines of the new boot at the end.
The nRF52840 has no brownout flag: a brownout looks like a power-on reset, so it gives no report.
A power loss before the next boot loses a report that is still in RAM.

A Failure report has the state event, the init step that failed (for FAULT), the error code and the last 1 KB of log text.
The log text holds the reason, for example `afe_measure failed (err -5)`.
If the flash write fails, the report stays in RAM, `hs crash show` still prints it, and the next boot writes it again.

`CONFIG_CRASH_REPORT` turns the reports on. It is `y` by default.
`src/crash/crash_report.h` is the only definition of the report layout.

### Decode a report on the laptop

`tools/crash_decode.py` reads the reports over the shell port, decodes them, and shows the source line for each code address.
It finds the ELF by the GNU build ID in the report.
The `git` value comes from `git describe` when CMake configures the build, so it can be old after an incremental build; the build ID is always correct.
`ci/flash.ps1` copies each flashed ELF to `firmware/build-archive/<build id>.elf`, which git ignores.

```bash
uv run firmware/tools/crash_decode.py
uv run firmware/tools/crash_decode.py --port COM12 --clear
uv run firmware/tools/crash_decode.py --file dump.txt --elf build/firmware/zephyr/zephyr.elf
python firmware/tools/crash_decode.py --selftest
```

With no `--port`, the tool uses `HS_DK_PORT` or the one J-Link shell port it finds.
`--clear` saves the dump to `firmware/build-archive/dumps/` and then deletes the reports on the board.
If the ELF is not in the archive, pass it with `--elf`. A build ID that does not match gives a warning.

## Bench build

The default build has no bench hooks.
`prj_bench.conf` turns on `CONFIG_BENCH_HOOKS` on top of `prj.conf`, for bench work only:

```bash
west build -p always -b nrf52840dk/nrf52840 firmware -- -DEXTRA_CONF_FILE=prj_bench.conf
```

In an nRF Connect build configuration, keep `prj.conf` as the base configuration and add `prj_bench.conf` as an extra Kconfig fragment.
Do not build with `-DFILE_SUFFIX=bench`, because Zephyr then uses `prj_bench.conf` instead of `prj.conf`.

The bench build adds these shell arguments and commands:

- `hs batt <mv>` and `hs batt auto` set a fixed battery voltage or go back to the ADC.
  A fixed voltage can bypass the battery lockout.
- `hs vbus 0`, `hs vbus 1` and `hs vbus auto` set a fixed charger state or go back to the hardware.
  `hs vbus 0` bypasses the VBUS lockout.
- `hs store fault 1` makes every record write fail until `hs store fault 0`.
- `hs crash test panic`, `fault` or `assert` causes that fatal error, to test the Crash report.

In the default build, `hs batt` and `hs vbus` only print, and the shell rejects an argument with `wrong parameter count`.
`hs store fault` does not exist, and `hs store` lists only `list`, `stat` and `clear`.
`hs crash test` does not exist.
The overrides and the fault live in RAM, so a reset clears them.
Flash the default build again when the bench work is done.
