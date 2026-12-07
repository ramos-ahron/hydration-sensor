#include "ble/ble_service.h"
#include "common/enum_to_string.h"
#include "fsm/state_boot.h"
#include "fsm/state_common.h"
#include "fsm/state_error.h"
#include "fsm/state_fault.h"
#include "fsm/state_idle.h"
#include "fsm/state_machine.h"
#include "fsm/state_measuring.h"
#include "fsm/state_pairing.h"
#include "fsm/state_processing.h"
#include "fsm/state_shutdown.h"
#include "fsm/state_sleep.h"
#include "fsm/uplink.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#define BATTERY_BEAT_MS         5000
#define SHUTDOWN_PRESS_FLASH_MS 2000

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
    { STATE_BOOT, STATE_EVENT_INIT_OK, STATE_IDLE },
    { STATE_BOOT, STATE_EVENT_INIT_FAIL, STATE_FAULT },
    { STATE_BOOT, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_FAULT, STATE_EVENT_BUTTON_SHORT, STATE_BOOT },
    { STATE_FAULT, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_IDLE, STATE_EVENT_BUTTON_SHORT, STATE_MEASURING },
    { STATE_IDLE, STATE_EVENT_AUTO_TRIGGER, STATE_MEASURING },
    { STATE_IDLE, STATE_EVENT_TIMER_TRIGGER, STATE_MEASURING },
    { STATE_IDLE, STATE_EVENT_BUTTON_LONG, STATE_PAIRING },
    { STATE_IDLE, STATE_EVENT_SLEEP_GUARD, STATE_SLEEP },
    { STATE_IDLE, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_MEASURING, STATE_EVENT_ACQUIRED_SAMPLES, STATE_PROCESSING },
    { STATE_MEASURING, STATE_EVENT_SENSOR_FAULT, STATE_ERROR },
    { STATE_MEASURING, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_PROCESSING, STATE_EVENT_STORE_DONE, STATE_IDLE },
    { STATE_PROCESSING, STATE_EVENT_WRITE_ERROR, STATE_ERROR },
    { STATE_PROCESSING, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_ERROR, STATE_EVENT_BUTTON_SHORT, STATE_IDLE },
    { STATE_ERROR, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_PAIRING, STATE_EVENT_CONNECTION_COMPLETE, STATE_IDLE },
    { STATE_PAIRING, STATE_EVENT_BUTTON_SHORT, STATE_IDLE },
    { STATE_PAIRING, STATE_EVENT_PAIRING_TIMEOUT, STATE_IDLE },
    { STATE_PAIRING, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_SLEEP, STATE_EVENT_BUTTON_SHORT, STATE_BOOT },
    { STATE_SLEEP, STATE_EVENT_BATTERY_CRITICAL, STATE_SHUTDOWN },
    { STATE_SHUTDOWN, STATE_EVENT_BATTERY_MARGIN_OK, STATE_BOOT },
    { STATE_SHUTDOWN, STATE_EVENT_BUTTON_SHORT, STATE_BOOT },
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

static bool radio_on(void)
{
    switch (state) {
        case STATE_IDLE:
        case STATE_MEASURING:
        case STATE_PROCESSING:
        case STATE_ERROR:
        case STATE_PAIRING:
            return true;
        case STATE_BOOT:
        case STATE_FAULT:
        case STATE_SLEEP:
        case STATE_SHUTDOWN:
            return false;
    }
    return false;
}

static bool state_shows_battery_beat(void)
{
    return state != STATE_BOOT && state != STATE_SLEEP && state != STATE_SHUTDOWN;
}

static void battery_led(void)
{
    if (state_shows_battery_beat() && battery_level() == BATTERY_LEVEL_LOW) {
        led_request(LED_PRIO_BATTERY, LED_YELLOW, LED_PAT_BEAT, BATTERY_BEAT_MS, 0);
    } else {
        led_clear(LED_PRIO_BATTERY);
    }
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
        case STATE_BOOT:
            state_boot_run(from);
            break;

        case STATE_FAULT:
            state_fault_run(from);
            break;

        case STATE_IDLE:
            state_idle_run(from);
            break;

        case STATE_MEASURING:
            state_measuring_run(from);
            break;

        case STATE_PROCESSING:
            state_processing_run(from);
            break;

        case STATE_ERROR:
            state_error_run(from, event);
            break;

        case STATE_PAIRING:
            state_pairing_run(from);
            break;

        case STATE_SLEEP:
            state_sleep_run(from);
            break;

        case STATE_SHUTDOWN:
            shutdown_needs_press = from == STATE_FAULT;
            state_shutdown_run(from);
            break;
    }
    battery_led();
}

static bool transition(state_event_e event)
{
    for (size_t i = 0; i < ARRAY_SIZE(state_transitions); i++) {
        if (state == state_transitions[i].from && event == state_transitions[i].event) {
            state_enter(state_transitions[i].from, event, state_transitions[i].to);
            return true;
        }
    }
    return false;
}

static bool link_event(state_event_e event)
{
    if (event == STATE_EVENT_CONNECTION_COMPLETE) {
        if (!radio_on()) {
            (void)ble_disconnect();
            return true;
        }
        uplink_connected();
        (void)transition(event);
        led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE, 0, 0);
        return true;
    }
    if (event == STATE_EVENT_LINK_LOST) {
        uplink_link_lost();
        if (radio_on() && state != STATE_PAIRING) {
            ble_adv_bonded();
        }
        return true;
    }
    if (event == STATE_EVENT_TX_KICK
        || event == STATE_EVENT_TX_DONE
        || event == STATE_EVENT_BLE_SUBSCRIBED) {
        (void)uplink_process_event(event);
        return true;
    }
    return false;
}

static bool store_computed_result(state_event_e event)
{
    if (event != STATE_EVENT_COMPUTE_DONE) {
        return false;
    }

    const int err = state_processing_store_result();

    if (err == 0) {
        fsm_post(STATE_EVENT_TX_KICK);
    }
    (void)transition(err == 0 ? STATE_EVENT_STORE_DONE : STATE_EVENT_WRITE_ERROR);
    return true;
}

static bool internal_event(state_event_e event)
{
    switch (state) {
        case STATE_IDLE:
            return state_idle_process_event(event);
        case STATE_PROCESSING:
            return store_computed_result(event);
        case STATE_PAIRING:
            return state_pairing_process_event(event);
        case STATE_BOOT:
        case STATE_FAULT:
        case STATE_MEASURING:
        case STATE_ERROR:
        case STATE_SLEEP:
        case STATE_SHUTDOWN:
            return false;
    }
    return false;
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
    state = STATE_BOOT;
    LOG_INF("start -> %s", state_to_string(state));
    state_boot_run(STATE_BOOT);
    battery_led();
}

void state_machine_process_event(state_event_e event)
{
    if (event == STATE_EVENT_BATTERY_CHANGED) {
        if (state != STATE_SHUTDOWN && battery_level() == BATTERY_LEVEL_CRITICAL) {
            event = STATE_EVENT_BATTERY_CRITICAL;
        } else if (state == STATE_SHUTDOWN
                   && !shutdown_needs_press
                   && battery_level() != BATTERY_LEVEL_CRITICAL) {
            event = STATE_EVENT_BATTERY_MARGIN_OK;
        } else if (state != STATE_SHUTDOWN) {
            battery_led();
            return;
        }
    } else if (state == STATE_SHUTDOWN && event == STATE_EVENT_BUTTON_SHORT) {
        const bool press_leaves = shutdown_needs_press && battery_level() != BATTERY_LEVEL_CRITICAL;

        if (!press_leaves) {
            led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_FAST, 0, SHUTDOWN_PRESS_FLASH_MS);
            return;
        }
    }

    if (internal_event(event) || link_event(event)) {
        return;
    }
    (void)transition(event);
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
