# The state machine routes events in a fixed order

`state_machine_process_event()` applies these rules in this order.
Rules 1 and 2 change the event and pass it on.
A later rule that handles the event ends the routing.
`firmware/tests/fsm` has one case for each rule, named `test_ruleN_...`, so change the order only together with this ADR and those cases.

1. `BATTERY_CHANGED` in INIT, INIT_FAULT, ACTIVE or SLEEP becomes `BATTERY_CRITICAL` when `battery_level()` is CRITICAL. The level is read when the event leaves the queue, so an old event in the queue cannot shut down a battery that recovered.
2. `BATTERY_CHANGED` in SHUTDOWN becomes `BATTERY_MARGIN_OK` when the level is not CRITICAL. A SHUTDOWN that was entered from INIT_FAULT does not take this rule.
3. `BUTTON_SHORT` in SHUTDOWN shows red FAST for 2 s and ends the routing, so the user sees that the device is off because of the battery. Only a SHUTDOWN entered from INIT_FAULT, with a level that is not CRITICAL, lets the press go on to rule 8.
4. ACTIVE: while the BLE region is in PAIRING, `BUTTON_SHORT` goes to the BLE region only.
5. ACTIVE: each `SLEEP_GUARD` ends a sleep period of the **Uplink** (ADR 0004). `SLEEP_GUARD` is dropped while the measurement region is not idle, the BLE region is in PAIRING, or the **Uplink** to a CONNECTED peer holds sleep. `SLEEP_GUARD` starts its timer again only when the measurement region is idle.
6. ACTIVE: a `BATTERY_CHANGED` that rule 1 did not change only sets the battery LED.
7. ACTIVE: the measurement region gets the event first, and then the BLE region. The BLE region gets `measurement_busy` as it was before the measurement region ran. The regions keep their own guards, for example M_IDLE at CRITICAL and `BUTTON_LONG` while a measurement runs. `BUTTON_LONG` is the only event whose result depends on `measurement_busy`, and the measurement region never uses it, so the order of the two regions is not visible for that event.
8. The top-level table gets the event if no region used it. The INIT_FAULT rows are only in this table: `BUTTON_SHORT` goes to INIT, and `BATTERY_CRITICAL` goes to SHUTDOWN.

A SHUTDOWN that the machine entered from INIT_FAULT does not recover when the battery level rises.
It leaves only on a short press while the level is not CRITICAL, which is the exit rule of INIT_FAULT.
Thus a cell that rebounds by `BATT_MARGIN_MV` or more cannot cycle INIT, INIT_FAULT, SHUTDOWN, INIT.
A SHUTDOWN entered from any other state recovers when the level is not CRITICAL.
The flag `shutdown_needs_press` holds this in RAM only.

The FSM timers accept one race.
A timer can expire and put its event in `fsm_msgq` just before the code starts the timer again, and a cancel cannot remove that event.
`k_work_cancel_delayable_sync()` only waits for the handler, so it cannot take the event back either, and `fsm_timer_stop()` uses the plain cancel.
The worst result is an early sleep, an early measurement or an early end of PAIRING, and we accept it.
Only `FSM_TIMER_INIT` has two events, and INIT starts it again only after it expired, so the handler cannot read a new event for an old expiry.

Revisit this decision if a new event must reach both regions in a different order, or if an early timer event can cause harm.
