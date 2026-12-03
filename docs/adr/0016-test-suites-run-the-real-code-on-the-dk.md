# Test suites run the real code on the DK

Each ztest suite builds the real module and replaces only the modules that it calls.
`tests/fsm` builds every file in `src/fsm` (the state machine, each state and the **Uplink**), and `src/fakes.c` replaces the leaf modules.
Each fake counts its calls and does no work.
A fake that can fail returns success, so INIT ends with `INIT_OK`.
Only the test thread calls the fakes, so they do not lock (ADR 0009).
Before each test, `before()` stops the FSM timers and then empties `fsm_msgq`, so an event from the last test cannot reach the next one.
A timer handler cannot be part-way through while `before()` runs, because the system work queue is a cooperative thread with a higher priority than the test thread.
In `tests/pipeline`, the pipeline work queue writes the recorders before it posts its event, and the test thread reads them after it takes `pipeline_done`, so the semaphore orders the two threads.
`tests/fsm` keeps `CONFIG_ASSERT=y`, as the app does, because the states assert their legal predecessors.

The suites also run on the DK, so they must not damage the app data in flash:

- `tests/record` and `tests/uplink` use their own settings root (`CONFIG_RECORD_SETTINGS_ROOT="hs_test"`) and delete it at the end of the suite.
- Their board overlays put `storage_partition` on the flash area of the app settings partition (`settings_storage`). The board default (0xf8000, size 0x8000) overlaps that partition.

The test suites do not use the app overlay, so they have no battery ADC channel.
Thus, in `tests/safety`, a reading without the override is `BATT_UNKNOWN`, and `test_auto_restores_unknown` checks that it keeps the level (ADR 0013).

The tests pin the numbers from the requirement, and not the private constants of the code.
`tests/uplink` defines `READ_RETRY_MS` 100 and `READ_ATTEMPTS` 3 from issue #18, so the test checks the requirement and not a copy of the code.
The golden record in `ble_decode.py` copies bytes 0 to 15 from `test_golden_offsets` in `tests/packet`.
Its CRC (0xadec) came from a separate bitwise CRC-16/CCITT-FALSE, and not from the script, so the self-test can fail.

Revisit this decision if a suite cannot run on the DK, or if a requirement number changes.
