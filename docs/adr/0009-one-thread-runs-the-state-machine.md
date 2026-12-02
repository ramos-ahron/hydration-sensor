# One thread runs the state machine

The main thread runs the state machine, and it is the only thread that changes state machine data.
The main loop waits on `fsm_msgq` and gives each event to `state_machine_process_event()`.
Other contexts only post events with `fsm_post()`, which does not block and drops the event with a warning when the queue is full.

The rule covers these modules and data:

- `state_machine.c`: the current state, `shutdown_needs_press` and the timer slots. `state_machine_state()` reads the state with no lock.
- The BLE and measurement regions, and the **Uplink** (`uplink.c`). Call each function in `uplink.h` and `state_ble.h` from the state machine thread.
- The **Uplink** skip state and sleep period state are in RAM only, and the state machine thread owns them. The one exception is `read_wait`: the state machine thread sets it, and `tx_retry_fn()` on the system work queue clears it, so it is atomic.
- `pipeline_stop()` blocks until a running step ends, so only the state machine thread calls it. A step that ended may still have posted its event.

The LED module has its own lock, because the system work queue runs `led_work` and other threads set the LED.
`led_update()` takes the spinlock itself, so a caller must not hold it: a Zephyr spinlock is not recursive.

Timer handlers, the BLE callbacks, the button callback, the battery work item and the pipeline work queue run in other contexts, and they post events only.
Because one thread owns the data, the state machine needs no locks.
The ztest suites use the same rule: the test thread is the state machine thread, it calls `state_machine_process_event()` itself, and no thread reads `fsm_msgq`.

Revisit this decision if a second thread must change state machine data, for example a shell command that changes the state.
