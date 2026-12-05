#include "fakes.h"
#include "fsm/state_common.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <stdio.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#define GUARD_WAIT_MS (SLEEP_GUARD_MS + 500)
#define MAX_POSTED    64

static void process(state_event_e event)
{
    state_machine_process_event(event);
}

static bool process_posted(state_event_e want)
{
    state_event_e event;
    bool seen = false;

    for (int i = 0; i < MAX_POSTED; i++) {
        if (k_msgq_get(&fsm_msgq, &event, K_NO_WAIT) != 0) {
            return seen;
        }
        seen = seen || event == want;
        process(event);
    }
    zassert_unreachable("more than %d posted events", MAX_POSTED);
    return seen;
}

static bool event_posted_within(state_event_e want, int32_t ms)
{
    const int64_t end = k_uptime_get() + ms;
    state_event_e event;

    for (int64_t left = ms; left > 0; left = end - k_uptime_get()) {
        if (k_msgq_get(&fsm_msgq, &event, K_MSEC(left)) == 0 && event == want) {
            return true;
        }
    }
    return false;
}

static void restart_init(void)
{
    for (int i = 0; i < FSM_TIMER_COUNT; i++) {
        fsm_timer_stop(i);
    }
    k_msgq_purge(&fsm_msgq);
    state_machine_init();
    zassert_equal(state_machine_state(), STATE_INIT);
}

static void battery_changes_to(battery_level_e level)
{
    fake_battery_level_set(level);
    process(STATE_EVENT_BATTERY_CHANGED);
}

static void go_to(state_top_e target)
{
    switch (target) {
        case STATE_INIT:
            break;
        case STATE_INIT_FAULT:
            process(STATE_EVENT_INIT_FAIL);
            break;
        case STATE_ACTIVE:
            process(STATE_EVENT_INIT_OK);
            break;
        case STATE_SLEEP_PREP:
            go_to(STATE_ACTIVE);
            process(STATE_EVENT_SLEEP_GUARD);
            break;
        case STATE_SLEEP:
            go_to(STATE_SLEEP_PREP);
            process(STATE_EVENT_PREP_COMPLETE);
            break;
        case STATE_SHUTDOWN:
            zassert_unreachable("use shut_down_from() to reach SHUTDOWN");
            break;
    }
    zassert_equal(state_machine_state(), target, "go_to(%d) ended in %d", target,
                  state_machine_state());
}

static void assert_stopped_since(const struct fake_calls *was, const char *where)
{
    const struct fake_calls *now = fake_calls();

    zassert_equal(now->pipeline_stop, was->pipeline_stop + 1,
                  "%s: pipeline_stop called %d times, want 1", where,
                  now->pipeline_stop - was->pipeline_stop);
    zassert_equal(now->ble_adv_stop, was->ble_adv_stop + 1,
                  "%s: ble_adv_stop called %d times, want 1", where,
                  now->ble_adv_stop - was->ble_adv_stop);
    zassert_equal(now->ble_disconnect, was->ble_disconnect + 1,
                  "%s: ble_disconnect called %d times, want 1", where,
                  now->ble_disconnect - was->ble_disconnect);
}

static void shut_down_from(state_top_e from)
{
    struct fake_calls was;
    char where[32];

    snprintf(where, sizeof(where), "CRITICAL in %d", from);
    go_to(from);
    was = *fake_calls();
    battery_changes_to(BATTERY_LEVEL_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "CRITICAL in %d: state %d, want SHUTDOWN",
                  from, state_machine_state());
    assert_stopped_since(&was, where);
}

static void assert_led_last(led_prio_e prio, led_color_e color, led_pattern_e pattern)
{
    const struct fake_led_request *led = &fake_calls()->led_last;

    zassert_true(fake_calls()->led_request > 0, "no LED request");
    zassert_equal(led->prio, prio, "prio %d, want %d", led->prio, prio);
    zassert_equal(led->color, color, "color %d, want %d", led->color, color);
    zassert_equal(led->pattern, pattern, "pattern %d, want %d", led->pattern, pattern);
}

static void assert_red_fast_2s(void)
{
    assert_led_last(LED_PRIO_FAULT, LED_RED, LED_PAT_FAST);
    zassert_equal(fake_calls()->led_last.duration_ms, 2000, "duration %u ms, want 2000",
                  (unsigned int)fake_calls()->led_last.duration_ms);
}

static void before(void *f)
{
    ARG_UNUSED(f);

    fake_reset();
    restart_init();
}

ZTEST_SUITE(fsm, NULL, NULL, before, NULL, NULL);

ZTEST(fsm, test_battery_critical_shuts_down_from_every_state)
{
    const state_top_e states[] = { STATE_INIT, STATE_INIT_FAULT, STATE_ACTIVE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
    }
}

ZTEST(fsm, test_shutdown_recovers_at_low_by_itself)
{
    const state_top_e states[] = { STATE_INIT, STATE_ACTIVE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
        battery_changes_to(BATTERY_LEVEL_CRITICAL);
        zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                      "CRITICAL again in SHUTDOWN from %d: state %d", states[i],
                      state_machine_state());
        battery_changes_to(BATTERY_LEVEL_LOW);
        zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from %d: state %d",
                      states[i], state_machine_state());
    }
}

ZTEST(fsm, test_shutdown_from_init_fault_ignores_margin_ok)
{
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                  "LOW in SHUTDOWN from INIT_FAULT: state %d", state_machine_state());
    battery_changes_to(BATTERY_LEVEL_OK);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "OK in SHUTDOWN from INIT_FAULT: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_init_fault_leaves_on_press)
{
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "LOW before the press: state %d",
                  state_machine_state());
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "short press at LOW: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_active_after_init_fault_recovers_by_itself)
{
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "short press at LOW: state %d",
                  state_machine_state());
    shut_down_from(STATE_ACTIVE);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from ACTIVE: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_press_at_critical_flashes_red)
{
    const state_top_e states[] = { STATE_INIT, STATE_INIT_FAULT, STATE_ACTIVE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
        process(STATE_EVENT_BUTTON_SHORT);
        zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                      "short press at CRITICAL in SHUTDOWN from %d: state %d", states[i],
                      state_machine_state());
        assert_red_fast_2s();
    }
}

ZTEST(fsm, test_pairing_button_short_goes_to_ble_only)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_LONG);
    zassert_equal(fake_calls()->ble_adv_pairing, 1, "PAIRING not entered");
    const int bonded = fake_calls()->ble_adv_bonded;

    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1, "PAIRING did not end");
    zassert_equal(fake_calls()->pipeline_measure, 0, "the press also started a measurement");

    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement outside PAIRING");
}

ZTEST(fsm, test_sleep_guard_waits_while_measuring)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "SLEEP_GUARD while measuring: state %d",
                  state_machine_state());
    zassert_false(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                  "the timer started again while measuring");
}

ZTEST(fsm, test_sleep_guard_restarts_in_pairing)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_LONG);
    zassert_equal(fake_calls()->ble_adv_pairing, 1, "PAIRING not entered");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "SLEEP_GUARD in PAIRING: state %d",
                  state_machine_state());
    zassert_true(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                 "the timer did not start again in PAIRING");
}

ZTEST(fsm, test_sleep_guard_waits_once_for_an_unsent_record)
{
    go_to(STATE_ACTIVE);
    fake_unsent_set(true);
    process(STATE_EVENT_CONNECTION_COMPLETE);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, 1, "the Uplink did not try to send");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_ACTIVE,
                  "SLEEP_GUARD while CONNECTED with an unsent Record: state %d",
                  state_machine_state());
    zassert_true(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                 "the timer did not start again while a Record is unsent");

    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP,
                  "SLEEP_GUARD while CONNECTED with a stalled Uplink: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_sleep_guard_sleeps_when_connected_with_nothing_unsent)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_CONNECTION_COMPLETE);
    process(STATE_EVENT_TX_KICK);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP,
                  "SLEEP_GUARD while CONNECTED with no unsent Record: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_sleep_prep_stops_the_pipeline_and_ble_then_sleeps)
{
    struct fake_calls was;

    go_to(STATE_ACTIVE);
    was = *fake_calls();
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP, "SLEEP_GUARD in ACTIVE: state %d",
                  state_machine_state());
    assert_stopped_since(&was, "SLEEP_GUARD to SLEEP_PREP");
    zassert_true(process_posted(STATE_EVENT_PREP_COMPLETE), "SLEEP_PREP posted no PREP_COMPLETE");
    zassert_equal(state_machine_state(), STATE_SLEEP, "PREP_COMPLETE: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_battery_changed_in_active_sets_the_battery_led_only)
{
    go_to(STATE_ACTIVE);

    const int requests = fake_calls()->led_request;
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "LOW in ACTIVE: state %d",
                  state_machine_state());
    zassert_equal(fake_calls()->led_request, requests + 1, "no battery LED request");
    assert_led_last(LED_PRIO_BATTERY, LED_YELLOW, LED_PAT_BEAT);
    zassert_equal(fake_calls()->led_last.period_ms, 5000, "period %u ms, want 5000",
                  (unsigned int)fake_calls()->led_last.period_ms);

    const int clears = fake_calls()->led_clear;
    battery_changes_to(BATTERY_LEVEL_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "OK in ACTIVE: state %d",
                  state_machine_state());
    zassert_equal(fake_calls()->led_clear, clears + 1, "the battery LED stayed on");
}

ZTEST(fsm, test_measurement_region_gets_the_event_before_the_ble_region)
{
    go_to(STATE_ACTIVE);

    process(STATE_EVENT_CONNECTION_COMPLETE);
    zassert_equal(fake_calls()->led_last.prio, LED_PRIO_BLE, "CONNECTION_COMPLETE: prio %d",
                  fake_calls()->led_last.prio);
    zassert_equal(fake_calls()->led_last.pattern, LED_PAT_TRIPLE, "pattern %d",
                  fake_calls()->led_last.pattern);

    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement");

    process(STATE_EVENT_BUTTON_LONG);
    zassert_equal(fake_calls()->ble_adv_bonded, 1, "BUTTON_LONG left CONNECTED while measuring");
    process(STATE_EVENT_ACQUIRED_SAMPLES);
    process(STATE_EVENT_COMPUTE_DONE);
    process(STATE_EVENT_RESULT_TO_STORE);
    process(STATE_EVENT_STORE_DONE);
    process(STATE_EVENT_BUTTON_LONG);
    zassert_equal(fake_calls()->ble_adv_bonded, 2, "BUTTON_LONG did not leave CONNECTED when idle");
}

ZTEST(fsm, test_press_in_init_fault_restarts_init)
{
    go_to(STATE_INIT_FAULT);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "press in INIT_FAULT: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_init_ok_in_active_is_ignored)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_INIT_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "INIT_OK in ACTIVE: state %d",
                  state_machine_state());
}
