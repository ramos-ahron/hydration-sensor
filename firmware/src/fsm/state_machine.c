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
    { STATE_SHUTDOWN, STATE_EVENT_BUTTON_SHORT, STATE_INIT },
};

static state_top_e state;

static bool shutdown_needs_press;

static struct fsm_timer_slot timers[FSM_TIMER_COUNT];

static void timer_handler(struct k_work *work)
{
    const struct fsm_timer_slot *slot =
        CONTAINER_OF(k_work_delayable_from_work(work), struct fsm_timer_slot, dwork);

    fsm_post(slot->event);
}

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
    (void)k_work_cancel_delayable(&timers[timer].dwork);
}
