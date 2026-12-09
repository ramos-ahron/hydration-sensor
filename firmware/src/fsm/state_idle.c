#include "ble/ble_service.h"
#include "fsm/state_idle.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"
#include "uplink/uplink.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/__assert.h>

void state_idle_run(state_top_e from)
{
    __ASSERT(from == STATE_BOOT
                 || from == STATE_PROCESSING
                 || from == STATE_ERROR
                 || from == STATE_PAIRING,
             "IDLE entered from %d", from);

    if (from == STATE_BOOT) {
        uplink_grant_wake_credit();
    }
    if (!uplink_link_up()) {
        ble_adv_bonded();
    }

    if (IS_ENABLED(CONFIG_FSM_MEASURE_MODE_TIMER)) {
        fsm_timer_start(FSM_TIMER_MEASURE, STATE_EVENT_TIMER_TRIGGER,
                        CONFIG_MEASURE_INTERVAL_S * MSEC_PER_SEC);
    } else if (IS_ENABLED(CONFIG_FSM_MEASURE_MODE_CONTINUOUS)) {
        fsm_timer_start(FSM_TIMER_MEASURE, STATE_EVENT_AUTO_TRIGGER,
                        CONFIG_MEASURE_INTERVAL_S * MSEC_PER_SEC);
    }

    if (IS_ENABLED(CONFIG_FSM_MEASURE_MODE_MANUAL)) {
        uint32_t guard_ms = SLEEP_GUARD_MS;

        if (from == STATE_PROCESSING) {
            guard_ms += RESULT_DISPLAY_MS;
        }
        fsm_timer_start(FSM_TIMER_SLEEP_GUARD, STATE_EVENT_SLEEP_GUARD, guard_ms);
    }
}

bool state_idle_process_event(state_event_e *event)
{
    const bool trigger = *event == STATE_EVENT_BUTTON_SHORT
                         || *event == STATE_EVENT_AUTO_TRIGGER
                         || *event == STATE_EVENT_TIMER_TRIGGER;

    if (trigger && battery_level() == BATTERY_LEVEL_CRITICAL) {
        return true;
    }
    if (*event == STATE_EVENT_BUTTON_SHORT && !IS_ENABLED(CONFIG_FSM_MEASURE_MODE_MANUAL)) {
        return true;
    }
    if (*event == STATE_EVENT_SLEEP_GUARD && uplink_end_sleep_period()) {
        fsm_timer_start(FSM_TIMER_SLEEP_GUARD, STATE_EVENT_SLEEP_GUARD, SLEEP_GUARD_MS);
        return true;
    }
    return false;
}
