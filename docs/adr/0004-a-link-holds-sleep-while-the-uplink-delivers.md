# A link holds sleep while the Uplink delivers

While the BLE region is CONNECTED, ACTIVE drops SLEEP_GUARD and starts the timer again when the **Uplink** holds sleep (rule 5 in `state_machine.c`, `uplink_sleep_period_end()`).
Each SLEEP_GUARD in ACTIVE ends a sleep period.
The **Uplink** holds sleep when a good unsent **Record** may be left and it made progress in the period that ended.
Progress is a **Record** marked sent, a new **Record** stored, or a connection that has the credit.
Each wake gives the credit, and each **Record** marked sent gives it back, so a link that drops and comes back without a delivery is not progress.
When the **Uplink** finds no unsent **Record**, or makes no progress for one period, the next SLEEP_GUARD takes the device to SLEEP_PREP, which drops the link, also while the laptop stays connected.
Before this decision a connected laptop did not delay sleep at all, so SLEEP_PREP could end an **Uplink** part-way, and the rest of the **Records** waited for the next connection.

We rejected "never sleep while connected", because a laptop left connected would then keep the device awake with nothing to deliver.
We rejected "connected, with a time cap", because the cap is a second timer with no requirement behind its value.
We hold sleep from the connection until a search finds no unsent **Record**, not only while a **Record** is in flight.
The peer subscribes some time after the connection, and a send before that fails and leaves nothing in flight.
A **Record** stored after that search counts as unsent before its TX_KICK arrives, so a SLEEP_GUARD that the queue holds between the two cannot end the **Uplink**.
An **Unsendable record** does not hold sleep, because the **Uplink** steps past it.
Skipping one is not progress either, because each new connection skips the same **Records** again.

The progress condition bounds a stalled **Uplink**: the device sleeps at the end of the first period with no progress.
A period is SLEEP_GUARD_MS (10 s), or 20 s when it starts at a stored measurement, so the device sleeps 10 to 30 s after the last progress.
Without the condition, a peer that never subscribes, a lost TX_DONE, a `record_mark_sent()` that fails each time, or a link that keeps coming back would keep the device awake for as long as the peer stays connected.
We accept two costs, and in both the **Records** wait for the next connection:

- A peer that subscribes more than one period after it connects can lose the link before the first **Record**.
- A long run of **Records** that fail to read (about 200 ms each) can use up a period before the good **Records** behind them go out.

Revisit this decision if a central is expected to subscribe later than SLEEP_GUARD_MS after it connects, or when the wearable power budget (detailed design 4.11) is measured.
