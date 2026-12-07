---
paths:
  - "firmware/src/**/*.{c,h}"
---

# Concurrency, memory and data

## Concurrency and execution context

This firmware runs code in several contexts: the main thread (FSM loop), the system work queue,
the pipeline work queue, the sensor thread, kernel timer expiry functions (ISR context), GPIO and
input callbacks, and the shell thread.

- Each public function that is not safe from every context MUST have the contexts it may be
  called from in the thread rules below.

### Thread rules

- The main thread runs the state machine and is the only thread that changes state machine data.
  The main loop waits on `fsm_msgq` and gives each event to `state_machine_process_event()`.
- Every other context (timer handlers, BLE callbacks, the button callback, the battery work item,
  the pipeline work queue) only posts events with `fsm_post()`, which does not block and drops
  the event with a warning when the queue is full. Only `fsm_post()` writes to `fsm_msgq`.
- Call the functions in `uplink.h` and the `state_*.h` headers, and `pipeline_stop()`, only from the state
  machine thread. `pipeline_stop()` blocks until a running step ends.
- The sensor thread (`sensor_sampler`, priority `SENSOR_THREAD_PRIORITY`) samples the
  accelerometer between `sensor_sampling_begin()` and `sensor_sampling_end_wait()`. Its priority
  is above the pipeline queue's (a `BUILD_ASSERT` in `pipeline.c`), so the sample period holds
  during a sweep. Call both functions from one thread, begin first; `begin` takes
  `sampling_lock` and `end_wait` releases it. The pipeline waits for the lock (`K_FOREVER`);
  the shell's `hs ctx` does not (`K_NO_WAIT`), so it never blocks the shell and its log output
  for a sweep. `end_wait` blocks until the sampler stops: after at least
  `ACCEL_WINDOW_SAMPLES` samples, or at once when the accelerometer is missing or fails. The
  pipeline calls `end_wait` on every path that called `begin`, so sampling never outlives a
  measurement.
- The Uplink's `read_wait` is a shared flag: the state machine thread sets it and
  `tx_retry_fn()` on the system work queue clears it, so it is atomic.
- The LED module has its own spinlock, because the system work queue runs `led_work` and other
  threads set the LED. `led_update()` takes the lock itself, and a Zephyr spinlock is not
  recursive, so a caller must not hold it.
- In the ztest suites the test thread is the state machine thread, and no thread reads
  `fsm_msgq`.

### Context rules

- Code in ISR or timer-expiry context MUST NOT block: no `K_FOREVER`, no mutexes, no sleeping,
  no flash access. Use `K_NO_WAIT` and defer work with `k_work`.
- Protect state that more than one context touches:
  - `k_spinlock` when an ISR touches it.
  - `k_mutex` when only threads touch it (for example `batt_lock`).
  - `atomic_t` for single flags or counters.
- Keep lock regions short. Do not call code that can block while you hold a spinlock.
- Events into the state machine go through `fsm_post()`. Do not call
  `state_machine_process_event()` from anywhere except the main loop.
- Allocate kernel objects (`k_work_delayable`, `k_timer`, `k_msgq`, mutexes) statically with the
  `K_*_DEFINE` macros so their lifetime is the whole program.
- A callback that borrows a pointer MUST NOT keep it after the callback returns unless the
  owner guarantees the lifetime.
- The watchdog is a safety feature. Any code path that drives the sensor MUST run between
  `safety_drive_begin()` and `safety_drive_end()` and feed it at least every `DRIVE_WDT_MS`.
- `safety_init()` arms the hardware watchdog at boot. The nRF52840 WDT keeps running after a soft
  reset and has no STOP task, so the firmware feeds it from boot.
- The AFE driver contract: `afe_measure()` turns the drive on and turns it off before it returns;
  while the drive is on it calls `safety_drive_feed()` at least every `DRIVE_WDT_MS`;
  `afe_stop()` is safe to call at any time and more than once.

## Memory, integers, and data

- No heap (`malloc`, `k_malloc`, `k_heap`) in the firmware. Use static or stack storage. A
  deviation needs a stated reason and a bounded size.
- Keep large buffers off thread stacks. Check stack usage with the thread analyzer when you add
  work to a thread or work handler.
- Use `sizeof(buf)` or `ARRAY_SIZE(arr)` for bounds, never a repeated literal.
  When a size is needed in more than one place (a buffer and the function that fills it), name
  it once with a `#define` and use the name everywhere.
- Check every array index that comes from outside the module (enum values from callers, shell
  arguments) before you use it.
- Integer arithmetic:
  - Widen before you multiply if the result can exceed the operand type.
  - Check for a negative value before you cast signed to unsigned.
  - Check a narrowing cast when the value can exceed the target range.
  - Never divide by a value that can be zero.
- Floating point: do not compare computed values with `==`; use a tolerance that matches the
  measurement. Check for NaN on values from computation or external input. Prefer integer
  millivolts and milliseconds where precision allows.
- Data that is stored to flash or sent over BLE MUST have a defined byte layout (fixed-width
  fields, explicit endianness with `sys_put_le16()` and similar). Do not write a C struct straight
  to flash or to the radio. The wire format has its own rules in `ble-wire-format.md`.
