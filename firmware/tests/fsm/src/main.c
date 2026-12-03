#include "fakes.h"
#include "fsm/state_common.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

static void process(state_event_e event)
{
    state_machine_process_event(event);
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

static void shut_down_from(state_top_e from)
{
    go_to(from);
    battery_changes_to(BATTERY_LEVEL_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "CRITICAL in %d: state %d, want SHUTDOWN",
                  from, state_machine_state());
}

static void assert_red_fast_2s(void)
{
    const struct fake_calls *c = fake_calls();

    zassert_true(c->led_request > 0, "no LED request");
    zassert_equal(c->led_last.prio, LED_PRIO_FAULT, "prio %d", c->led_last.prio);
    zassert_equal(c->led_last.color, LED_RED, "color %d", c->led_last.color);
    zassert_equal(c->led_last.pattern, LED_PAT_FAST, "pattern %d", c->led_last.pattern);
    zassert_equal(c->led_last.duration_ms, 2000, "duration %u ms",
                  (unsigned int)c->led_last.duration_ms);
}

static void before(void *f)
{
    ARG_UNUSED(f);

    for (int i = 0; i < FSM_TIMER_COUNT; i++) {
        fsm_timer_stop(i);
    }
    k_msgq_purge(&fsm_msgq);
    fake_reset();
    state_machine_init();
    zassert_equal(state_machine_state(), STATE_INIT);
}

ZTEST_SUITE(fsm, NULL, NULL, before, NULL, NULL);

ZTEST(fsm, test_init_fault_critical_shuts_down)
{
    go_to(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "CRITICAL in INIT_FAULT: state %d",
                  state_machine_state());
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

ZTEST(fsm, test_shutdown_from_init_fault_press_at_critical_flashes_red)
{
    shut_down_from(STATE_INIT_FAULT);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "short press at CRITICAL: state %d",
                  state_machine_state());
    assert_red_fast_2s();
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

ZTEST(fsm, test_shutdown_from_init_recovers_by_itself)
{
    shut_down_from(STATE_INIT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from INIT: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_active_recovers_by_itself)
{
    shut_down_from(STATE_ACTIVE);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from ACTIVE: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_sleep_recovers_by_itself)
{
    shut_down_from(STATE_SLEEP);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from SLEEP: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_press_at_critical_flashes_red)
{
    shut_down_from(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "short press at CRITICAL: state %d",
                  state_machine_state());
    assert_red_fast_2s();
}

static bool sleep_guard_posted_within(int32_t ms)
{
    const int64_t end = k_uptime_get() + ms;
    state_event_e event;

    for (int64_t left = ms; left > 0; left = end - k_uptime_get()) {
        if (k_msgq_get(&fsm_msgq, &event, K_MSEC(left)) == 0 && event == STATE_EVENT_SLEEP_GUARD) {
            return true;
        }
    }
    return false;
}

ZTEST(fsm, test_rule1_battery_changed_at_critical_becomes_battery_critical)
{
    const state_top_e states[] = { STATE_INIT, STATE_INIT_FAULT, STATE_ACTIVE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
    }

    before(NULL);
    go_to(STATE_ACTIVE);
    battery_changes_to(BATTERY_LEVEL_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "OK in ACTIVE: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_rule2_shutdown_battery_changed_not_critical_becomes_margin_ok)
{
    shut_down_from(STATE_ACTIVE);
    battery_changes_to(BATTERY_LEVEL_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "CRITICAL in SHUTDOWN: state %d",
                  state_machine_state());
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_INIT, "LOW in SHUTDOWN from ACTIVE: state %d",
                  state_machine_state());

    before(NULL);
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                  "LOW in SHUTDOWN from INIT_FAULT: state %d", state_machine_state());
}

ZTEST(fsm, test_rule3_shutdown_button_short_shows_red_fast)
{
    shut_down_from(STATE_SLEEP);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "short press at CRITICAL: state %d",
                  state_machine_state());
    assert_red_fast_2s();

    before(NULL);
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "short press at LOW: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_rule4_pairing_button_short_goes_to_ble_only)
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

ZTEST(fsm, test_rule5_sleep_guard_waits_for_idle_measurement_pairing_and_uplink)
{
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "SLEEP_GUARD while measuring: state %d",
                  state_machine_state());
    zassert_false(sleep_guard_posted_within(SLEEP_GUARD_MS + 500),
                  "the timer started again while measuring");

    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BUTTON_LONG);
    zassert_equal(fake_calls()->ble_adv_pairing, 1, "PAIRING not entered");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "SLEEP_GUARD in PAIRING: state %d",
                  state_machine_state());
    zassert_true(sleep_guard_posted_within(SLEEP_GUARD_MS + 500),
                 "the timer did not start again in PAIRING");

    before(NULL);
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
    zassert_true(sleep_guard_posted_within(SLEEP_GUARD_MS + 500),
                 "the timer did not start again while a Record is unsent");

    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP,
                  "SLEEP_GUARD while CONNECTED with a stalled Uplink: state %d",
                  state_machine_state());

    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_CONNECTION_COMPLETE);
    process(STATE_EVENT_TX_KICK);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP,
                  "SLEEP_GUARD while CONNECTED with no unsent Record: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_rule6_active_battery_changed_sets_the_battery_led_only)
{
    go_to(STATE_ACTIVE);

    const int requests = fake_calls()->led_request;
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "LOW in ACTIVE: state %d",
                  state_machine_state());
    zassert_equal(fake_calls()->led_request, requests + 1, "no battery LED request");
    zassert_equal(fake_calls()->led_last.prio, LED_PRIO_BATTERY, "prio %d",
                  fake_calls()->led_last.prio);
    zassert_equal(fake_calls()->led_last.color, LED_YELLOW, "color %d",
                  fake_calls()->led_last.color);
    zassert_equal(fake_calls()->led_last.pattern, LED_PAT_BEAT, "pattern %d",
                  fake_calls()->led_last.pattern);
    zassert_equal(fake_calls()->led_last.period_ms, 5000, "period %u ms",
                  (unsigned int)fake_calls()->led_last.period_ms);

    const int clears = fake_calls()->led_clear;
    battery_changes_to(BATTERY_LEVEL_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "OK in ACTIVE: state %d",
                  state_machine_state());
    zassert_equal(fake_calls()->led_clear, clears + 1, "the battery LED stayed on");
}

ZTEST(fsm, test_rule7_measurement_region_then_ble_region_get_the_event)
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

ZTEST(fsm, test_rule8_top_level_table_gets_the_event)
{
    go_to(STATE_INIT_FAULT);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "press in INIT_FAULT: state %d",
                  state_machine_state());

    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP, "SLEEP_GUARD in ACTIVE: state %d",
                  state_machine_state());
    process(STATE_EVENT_PREP_COMPLETE);
    zassert_equal(state_machine_state(), STATE_SLEEP, "PREP_COMPLETE: state %d",
                  state_machine_state());

    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_BATTERY_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "BATTERY_CRITICAL in ACTIVE: state %d",
                  state_machine_state());

    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_INIT_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "INIT_OK in ACTIVE: state %d",
                  state_machine_state());
}
