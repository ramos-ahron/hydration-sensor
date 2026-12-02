# What each state does on entry, and why

The state functions do some steps that the code does not explain.
This ADR keeps the reasons.

INIT stays on screen for `INIT_DWELL_MS` before its timer posts `INIT_OK` or `INIT_FAIL`, so the user can see it.
INIT calls `afe_stop()` after `afe_init()`, because a reset of the MCU does not reset the MAX30009, and a drive can still be on.
INIT_FAULT shows red FAST and has no retry code, because a short press retries INIT through the transition table.

SHUTDOWN calls `pipeline_stop()` first.
A battery event can take the device out of ACTIVE during a sweep, and the drive must be off before anything else.
Whether SHUTDOWN needs a preparation state is open (issue #12).

SLEEP is System ON idle: the main loop waits, and the kernel idles.
SLEEP has no power-down call, because a short press wakes the device to INIT, and the periodic battery check handles a shutdown.
SLEEP stops `FSM_TIMER_MEASURE`, and only a button press wakes the device.
Thus only a MANUAL build arms `SLEEP_GUARD`, and a TIMER or CONTINUOUS build stays awake for its next measurement.

The measurement region:

- Stores every result, also a **Reject**, because the **Reject reason** is data for the laptop. RESULT_READY posts `RESULT_TO_STORE` for every result.
- Shows no result color in RESULT_READY, because this build has no FTI category (detailed design 4.5.3).
- Stores the device-fault **Reject** in SENSOR_ERROR. If that write fails, the **Record** is lost, and the code only logs the error.
- After a stored measurement, starts the next interval at the end of the result display time (detailed design 4.5.1).

Revisit this decision if the device gets a power-down sleep mode, or if a result color is added.
