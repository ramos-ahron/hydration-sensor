# A watchdog failure refuses the drive and does not fault init

If the task watchdog cannot start, `safety_init` still returns 0, and the device does not go to INIT_FAULT.
Instead `safety_drive_begin` returns an error, and the pipeline does not turn on the AFE drive without a watchdog.
We rejected "fail init" because INIT_FAULT has no battery shutdown: a device in INIT_FAULT blinks red until the cell is exhausted (architecture review 04-verdict, row 5).
A watchdog fault would then cost the uplink and the battery shutdown, to block a drive that the drive guard already blocks.
A measurement refused for "watchdog unavailable" reuses `PIPELINE_REJECT_AFE`, so the wire format does not change, and the distinct log line is the only way to tell it apart from an AFE fault.

Revisit this decision if INIT_FAULT gets a battery shutdown (row 5).
Then failing init on a watchdog fault becomes a safe option again.

Revisited when row 5 was accepted: the fail-at-the-drive shape stays, because failing init on a watchdog fault would also stop the **Uplink**.
Since ticket #22, INIT_FAULT shuts down on a CRITICAL battery (`state_machine.c`), so the battery reason above no longer applies; the Uplink reason alone keeps this decision.
