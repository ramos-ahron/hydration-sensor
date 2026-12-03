# The Uplink sends each Record at least once, oldest first

The **Uplink** sends the unsent **Records** one at a time, oldest first (capstone 4.5.1 "Local copy").
Only one **Record** is in flight at a time.
A **Record** stays unsent in the **Log** until the `TX_DONE` handler marks it sent.
Thus, if the link goes down, the **Uplink** sends the **Record** again after the next connection.
The laptop can receive a **Record** two times, and we accept that, because a lost **Record** costs more than a duplicate.

The **Uplink** steps past an **Unsendable record** and goes on with the next one:

- A **Record** that does not parse is skipped at once. Old packet formats are not converted (ADR 0002).
- A read error is tried `READ_ATTEMPTS` (3) times in total, `READ_RETRY_MS` (100 ms) apart, through `tx_retry`. Then the **Record** is skipped. While a retry waits, only the `TX_KICK` from `tx_retry_fn()` reads again.
- The attempt count is per **Record** ID. A successful read and a new ID set it to 0.

A read error is transient (GLOSSARY.md, **Unsendable record**).
So each connection searches from the oldest **Record** again, and a **Record** that was skipped after a read error gets `READ_ATTEMPTS` new reads.
A skipped **Record** stays unsent in the **Log**.
`uplink_reset()` does not change the attempt count.

When no TX buffer is free, `ble_send()` returns `-ENOMEM` and sets `frag` to the next fragment to send.
The **Uplink** then sets `tx_stalled` and calls `ble_send()` again with the same `frag` after `TX_RETRY_MS`.
Thus a **Record** continues from the fragment that did not go out, and the receiver does not get a fragment two times.

The BLE region calls `uplink_reset()` each time it enters a substate.
`uplink_reset()` cancels `tx_retry`, but it cannot stop a `tx_retry_fn()` that already runs on the system work queue.
That `tx_retry_fn()` still posts `TX_KICK`, and we accept this: the extra `TX_KICK` starts a search from the oldest unsent **Record**, which is what the reset asks for.
After a reset, `uplink_sleep_period_end()` can report a good unsent **Record** until a search finds none.

Revisit this decision if the laptop must never see a duplicate, or if a read error turns out to be permanent on real flash.
