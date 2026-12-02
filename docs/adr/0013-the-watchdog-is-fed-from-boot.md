# The watchdog is fed from boot

`safety_init()` arms the hardware watchdog fallback at boot, and not at the first measurement.
`task_wdt` starts the hardware watchdog only at the first `task_wdt_add()`.
The nRF52840 WDT continues to run after a soft reset, and nothing can stop it, because it has no STOP task.
A measurement on the DK showed this: WDT RUNSTATUS stayed 1 after SYSRESETREQ, and a pin reset set it to 0.
Thus, after a soft reset, the firmware must feed the WDT from boot.
A failed watchdog start does not fail the init (ADR 0001).

The drive watchdog guards the AFE drive current.
The AFE driver is not written yet, and each `afe_*()` function returns `-ENOTSUP`.
The driver must obey these rules:

- `afe_measure()` turns the drive on, and it turns the drive off before it returns.
- While the drive is on, the driver calls `safety_drive_feed()` at least every `DRIVE_WDT_MS`.
- `afe_stop()` is safe to call at any time and more than one time. INIT and `pipeline_stop()` call it to stop a drive that can still be on.

`safety_reset_was_watchdog()` can run before `safety_init()`, so both call `reset_cause_read()`.
The first call reads and clears the reset cause, and a second call does nothing.

The battery level starts at OK.
When the board has no battery ADC channel, or the ADC does not start, `safety_init()` logs a warning and continues.
Each reading is then `BATT_UNKNOWN`, and an unknown reading keeps the level.
`hs batt <mv>` can still set the level on such a board (ADR 0015).

The battery level has hysteresis.
To leave a lower level, the voltage must be above the threshold plus `BATT_MARGIN_MV`.
This stops the level from changing back and forth near a threshold.

`battery_mv()` and `battery_level()` do not take `batt_lock`.
Each reads one aligned variable of 4 bytes or less, and the Cortex-M4 reads it in one access.
No caller needs the voltage and the level from the same reading.
The command `hs batt` can print the two from different readings.

Revisit this decision if the board changes to a chip whose watchdog stops at a soft reset, or if a caller needs the voltage and the level from one reading.
