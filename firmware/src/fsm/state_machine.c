#include "common/enum_to_string.h"
#include "fsm/state_active.h"
#include "fsm/state_common.h"
#include "fsm/state_init.h"
#include "fsm/state_init_fault.h"
#include "fsm/state_machine.h"
#include "fsm/state_shutdown.h"
#include "fsm/state_sleep.h"
#include "fsm/state_sleep_prep.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

struct state_transition {
    state_top_e from;
    state_event_e event;
    state_top_e to;
};

struct fsm_timer_slot {
    struct k_work_delayable dwork;
    state_event_e event;
};

LOG_MODULE_REGISTER(fsm, LOG_LEVEL_INF);

/**
 * @brief Message queue of the state machine.
 *
 * Button callbacks, timers and state logic post events to @c fsm_msgq. The main loop waits on
 * the queue and gives each event to state_machine_process_event(). That function finds the
 * transition and enters the new state.
 *
 * @note The queue holds a maximum of 16 events. Each event is a @c state_event_e.
 */
K_MSGQ_DEFINE(fsm_msgq, sizeof(state_event_e), 16, 4);

static const struct state_transition state_transitions[] = {
    { STATE_INIT, STATE_EVENT_INIT_OK, STATE_ACTIVE },
    { STATE_INIT, STATE_EVENT_INIT_FAIL, STATE_INIT_FAULT },
    { STATE_INIT, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_INIT_FAULT, STATE_EVENT_BUTTON_SHORT, STATE_INIT },
    { STATE_INIT_FAULT, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_ACTIVE, STATE_EVENT_SLEEP_GUARD, STATE_SLEEP_PREP },
    { STATE_ACTIVE, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_SLEEP_PREP, STATE_EVENT_PREP_COMPLETE, STATE_SLEEP },
    { STATE_SLEEP, STATE_EVENT_BUTTON_SHORT, STATE_INIT },
    { STATE_SLEEP, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_SHUTDOWN, STATE_EVENT_BATTERY_MARGIN_OK, STATE_INIT },
    { STATE_SHUTDOWN, STATE_EVENT_BUTTON_SHORT, STATE_INIT },  // Only when shutdown_needs_press.
};

static state_top_e state;

/**
 * @brief true while the machine is in a SHUTDOWN that it entered from INIT_FAULT.
 *
 * Such a SHUTDOWN does not recover when the battery level rises. It leaves only on a short press
 * while the level is not CRITICAL, which is the exit rule of INIT_FAULT. Thus a cell that
 * rebounds by BATT_MARGIN_MV or more cannot cycle INIT, INIT_FAULT, SHUTDOWN, INIT. A SHUTDOWN
 * entered from any other state recovers when the level is not CRITICAL.
 *
 * The flag is in RAM only. state_enter() sets it on each entry to SHUTDOWN, and
 * state_machine_process_event() reads it only in SHUTDOWN. Both run only on the FSM thread, so
 * the flag needs no lock.
 */
static bool shutdown_needs_press;

static struct fsm_timer_slot timers[FSM_TIMER_COUNT];

/**
 * @brief Post the event of an FSM timer when the timer expires.
 *
 * The system work queue thread runs this function. The function finds the timer slot that holds
 * @p work and posts the event of that slot.
 *
 * @param[in] work  Work item of the timer that expired.
 */
static void timer_handler(struct k_work *work)
{
    // Only FSM_TIMER_INIT has two events, and INIT starts it again only after it expired, so the
    // slot->event read cannot see a new event. An expiry can still put an event in fsm_msgq
    // just before a restart. A cancel cannot remove that event. The worst result is an early
    // sleep, an early measurement or an early end of PAIRING, so the code accepts it.

    /**
     * CONTAINER_OF() gets the timer slot from the pointer to its dwork member.
     */
    const struct fsm_timer_slot *slot =
        CONTAINER_OF(k_work_delayable_from_work(work), struct fsm_timer_slot, dwork);

    fsm_post(slot->event);
}

/**
 * @brief Make a top-level state transition.
 *
 * The function logs the transition and stores @p to as the current state. Then it stops every
 * timer and clears every LED request of the old state. Then it calls the run function of the new
 * state with @p from. The function does these steps also when @p from and @p to are the same.
 * When @p to is SHUTDOWN, the function also sets shutdown_needs_press to whether @p from is
 * INIT_FAULT.
 *
 * @param[in] from   State that the machine leaves.
 * @param[in] event  Event that caused the transition. Only the log uses this value.
 * @param[in] to     State that the machine enters.
 */
static void state_enter(state_top_e from, state_event_e event, state_top_e to)
{
    LOG_INF("%s -> %s (%s)", state_to_string(from), state_to_string(to),
            state_event_to_string(event));
    state = to;

    for (int i = 0; i < FSM_TIMER_COUNT; i++) {
        fsm_timer_stop(i);
    }
    led_clear_all();

    switch (to) {
        case STATE_INIT:
            state_init_run(from);
            break;

        case STATE_INIT_FAULT:
            state_init_fault_run(from);
            break;

        case STATE_ACTIVE:
            state_active_run(from);
            break;

        case STATE_SLEEP_PREP:
            state_sleep_prep_run(from);
            break;

        case STATE_SLEEP:
            state_sleep_run(from);
            break;

        case STATE_SHUTDOWN:
            shutdown_needs_press = from == STATE_INIT_FAULT;
            state_shutdown_run(from);
            break;
    }
}

void fsm_post(state_event_e event)
{
    if (k_msgq_put(&fsm_msgq, &event, K_NO_WAIT) != 0) {
        LOG_WRN("FSM queue full, dropped %s", state_event_to_string(event));
    }
}

void state_machine_init(void)
{
    for (int i = 0; i < FSM_TIMER_COUNT; i++) {
        k_work_init_delayable(&timers[i].dwork, timer_handler);
    }
    state = STATE_INIT;
    LOG_INF("start -> %s", state_to_string(state));
    state_init_run(STATE_INIT);
}

/*
 * Routing order of state_machine_process_event(). The code applies these rules in this order. Rules
 * 1 and 2 rewrite the event and pass it on. A later rule that handles the event ends the routing.
 * tests/fsm has one case per rule, named test_ruleN_..., so change the order only together with
 * this comment and those cases.
 *
 *  1. BATTERY_CHANGED in INIT, INIT_FAULT, ACTIVE or SLEEP becomes BATTERY_CRITICAL when
 *     battery_level() is CRITICAL. The level is read here, when the event leaves the queue, so an
 *     old queued event cannot shut down a battery that has recovered.
 *  2. BATTERY_CHANGED in SHUTDOWN becomes BATTERY_MARGIN_OK when the level is not CRITICAL, unless
 *     the SHUTDOWN was entered from INIT_FAULT (shutdown_needs_press). That SHUTDOWN does not
 *     take this rule.
 *  3. BUTTON_SHORT in SHUTDOWN shows red FAST for 2 s and ends the routing. Only a SHUTDOWN
 *     entered from INIT_FAULT, with a level that is not CRITICAL, lets the press go on to rule 8.
 *  4. ACTIVE: while the BLE region is in PAIRING, BUTTON_SHORT goes to the BLE region only.
 *  5. ACTIVE: each SLEEP_GUARD ends a sleep period of the Uplink (state_ble_sleep_period_end()).
 *     SLEEP_GUARD is dropped while the measurement region is not idle, the BLE region is in
 *     PAIRING, or the Uplink to a CONNECTED peer holds sleep: a good unsent Record may be left,
 *     and the Uplink made progress in the period that ended. SLEEP_GUARD starts its timer again
 *     only when the measurement region is idle. Thus a laptop that stays connected does not keep
 *     the board awake after the Uplink sends the last Record or stops making progress.
 *  6. ACTIVE: a BATTERY_CHANGED that rule 1 did not rewrite only sets the battery LED.
 *  7. ACTIVE: the measurement region gets the event first, then the BLE region. The BLE region
 *     gets measurement_busy as it was before the measurement region ran. The regions keep their
 *     own guards, for example M_IDLE at CRITICAL and BUTTON_LONG while measuring.
 *  8. The top-level table gets the event if no region used it. The INIT_FAULT rows are only in
 *     this table: BUTTON_SHORT goes to INIT, and BATTERY_CRITICAL goes to SHUTDOWN.
 */
void state_machine_process_event(state_event_e event)
{
    if (event == STATE_EVENT_BATTERY_CHANGED) {
        if ((state == STATE_INIT
             || state == STATE_INIT_FAULT
             || state == STATE_ACTIVE
             || state == STATE_SLEEP)
            && battery_level() == BATTERY_LEVEL_CRITICAL) {
            event = STATE_EVENT_BATTERY_CRITICAL;
        } else if (state == STATE_SHUTDOWN
                   && !shutdown_needs_press
                   && battery_level() != BATTERY_LEVEL_CRITICAL) {
            event = STATE_EVENT_BATTERY_MARGIN_OK;
        }
    } else if (state == STATE_SHUTDOWN && event == STATE_EVENT_BUTTON_SHORT) {
        const bool press_leaves = shutdown_needs_press && battery_level() != BATTERY_LEVEL_CRITICAL;

        if (!press_leaves) {
            // Show the user that the device is off because of the battery.
            led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_FAST, 0, 2000);
            return;
        }
    }

    if (state == STATE_ACTIVE && state_active_process_event(event)) {
        return;
    }

    for (size_t i = 0; i < ARRAY_SIZE(state_transitions); i++) {
        if (state == state_transitions[i].from && event == state_transitions[i].event) {
            state_enter(state_transitions[i].from, event, state_transitions[i].to);
            return;
        }
    }
}

state_top_e state_machine_state(void)
{
    return state;
}

void fsm_timer_start(fsm_timer_e timer, state_event_e event, uint32_t ms)
{
    timers[timer].event = event;
    (void)k_work_reschedule(&timers[timer].dwork, K_MSEC(ms));
}

void fsm_timer_stop(fsm_timer_e timer)
{
    // The _sync form only waits for timer_handler(). It cannot take back an event that the
    // handler already posted, so it gives no benefit here.
    (void)k_work_cancel_delayable(&timers[timer].dwork);
}
