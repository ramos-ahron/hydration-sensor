# The pipeline runs on its own work queue

The measurement and processing steps run on a work queue of their own, and not on the system work queue.
The steps block their queue while they run: `sensor_get_motion()` waits for a full motion window.
The FSM timers and the BLE retry run on the system work queue, so they must still run during a step.
The pipeline thread has a lower priority than the state machine thread (`PIPELINE_PRIORITY` 5, main thread 0), so the state machine stays responsive during a step.

Results:

- `pipeline_result()` is valid after `COMPUTE_DONE` and until the next `pipeline_measure()`.
- The measurement step starts each result with `INT16_MIN` in every value (ADR 0005), so a **Reject** that it stores shows which values the step did not read.
- A stub that returns `-ENOTSUP` means "not implemented". The step logs a warning and continues, so the device runs end to end before the BioZ and AFE code exist.

The context sensors:

- `sensor_init()` does not fail for a missing device. It logs the state of each device, and `sensor_get_motion()` and `sensor_get_temp()` report the error when they read. Thus a board without an accelerometer, such as the DK, still boots.
- The shell command `hs ctx` and the pipeline thread both call `sensor_get_motion()`, so a mutex protects the sample window.
- A stuck or disconnected accelerometer returns the same value for every sample. With real MEMS noise, the three axes do not stay identical bit for bit for a full window, so a window of identical samples is a fault.
- `sensor_get_temp()` rounds to the nearest 0.01 C. `val1` of a `sensor_value` is the integer part, and `val2` is the fraction in millionths with the sign of the value, so the code adds or subtracts 5000 before the division.

Revisit this decision if a step must run in parallel with another step, or if the real AFE driver needs a different thread.
