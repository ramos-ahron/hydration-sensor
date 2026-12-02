# Bench and test hooks stay out of the device image

Some functions exist only to test the device, and the device image must not have them.

Bench hooks need `CONFIG_BENCH_HOOKS=y`.
They are the setter arguments of `hs batt` and `hs vbus` (`safety_set_batt_override()`, `safety_set_vbus_override()`) and `hs store fault` (`record_inject_fault()`).
They can bypass the battery and VBUS lockouts and make every **Record** write fail.
`prj_bench.conf` turns them on as a fragment on top of `prj.conf`: `-DEXTRA_CONF_FILE=prj_bench.conf`.
Do not use `-DFILE_SUFFIX=bench`, because that builds with `prj_bench.conf` instead of `prj.conf`.
The test suites that call a bench hook turn it on in their own `prj.conf`.

Test hooks need an option from `firmware/tests/Kconfig.faults`: `CONFIG_RECORD_TEST_READ_FAULT`, `CONFIG_RECORD_TEST_META_WRITE_FAULT` or `CONFIG_SENSOR_TEST_OVERRIDE`.
A test suite's Kconfig sources that file with `rsource "../Kconfig.faults"`.
The app's Kconfig tree does not source it, so an app build cannot turn a test hook on.
The read fault fails every function that reads a **Record** from flash.
The metadata write fault fails only the metadata write, so a test can see what a failed metadata write leaves (ADR 0007).
`uplink_skip_count()` counts the skipped **Unsendable records** for `tests/uplink`, and no shell command or log line reads it.

CI checks the default image in two ways (`.github/workflows/build.yml`):

- By symbol: `nm -l` of `zephyr.elf` must not list a hook. `cmd_fault` (`hs store fault`) inlines `record_inject_fault()`, and `--gc-sections` drops the copy, so the check looks for `cmd_fault` in `record.c`. The match names `record.c`, so a `cmd_fault` in another module cannot match.
- By string: a rename of a handler or the inlining of a setter hides a name from `nm`, but not the text of the bench-only shell strings. Each string in the check is the exact literal from the source.

CI also builds with `CONFIG_FSM_ENUM_STRINGS=n`, because that option replaces the enum name functions with a stub (ADR 0003), and no other build uses it.

Revisit this decision if a field device needs a fault hook, for example for a service mode.
