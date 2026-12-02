#include "fakes.h"
#include "fsm/state_common.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

/**
 * @brief Give one event to the state machine, as the main loop does.
 *
 * @param[in] event  Event to process.
 */
static void process(state_event_e event)
{
    state_machine_process_event(event);
}

/**
 * @brief Set the battery level and give BATTERY_CHANGED to the state machine.
 *
 * The safety module posts BATTERY_CHANGED when the level changes. The state machine reads the
 * level with battery_level() when it processes the event.
 *
 * @param[in] level  New battery level.
 */
static void battery_changes_to(battery_level_e level)
{
    fake_battery_level_set(level);
    process(STATE_EVENT_BATTERY_CHANGED);
}

/**
 * @brief Drive the state machine from INIT to @p target with the shortest event path.
 *
 * Call it in INIT. before() leaves the machine there. SHUTDOWN has more than one way in, so use
 * shut_down_from() for it.
 *
 * @param[in] target  State to reach.
 */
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

/**
 * @brief Drive the state machine to @p from, then to SHUTDOWN with a CRITICAL battery.
 *
 * @param[in] from  State that the machine leaves to enter SHUTDOWN.
 */
static void shut_down_from(state_top_e from)
{
    go_to(from);
    battery_changes_to(BATTERY_LEVEL_CRITICAL);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "CRITICAL in %d: state %d, want SHUTDOWN",
                  from, state_machine_state());
}

/**
 * @brief Check that the last LED request is the 2 s red FAST fault flash.
 */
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

/**
 * @brief Start the state machine in INIT with an OK battery and no recorded calls.
 *
 * The test thread is the FSM thread: it calls state_machine_process_event() directly, and no
 * thread reads fsm_msgq. The function stops the FSM timers before state_machine_init() starts
 * their work items again. The system work queue is a cooperative thread with a higher priority,
 * so a timer handler cannot be part-way through while this thread runs. The function then
 * empties fsm_msgq, so events that the last test posted cannot fill it.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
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

/**
 * @brief Check that STATE_EVENT_SLEEP_GUARD arrives in fsm_msgq within @p ms.
 *
 * The function reads the queue until the time is over. It drops other events.
 *
 * @param[in] ms  Time to wait, in milliseconds.
 *
 * @return true if SLEEP_GUARD arrived.
 */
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

/*
 * One case per routing rule of state_machine_process_event(). The numbers are those of the
 * comment above that function. A case that needs a new start calls before() again.
 */

ZTEST(fsm, test_rule1_battery_changed_at_critical_becomes_battery_critical)
{
    const state_top_e states[] = { STATE_INIT, STATE_INIT_FAULT, STATE_ACTIVE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
    }

    // The level is read when the event leaves the queue. A BATTERY_CHANGED that is old by then
    // does not shut down a battery that recovered.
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

    // The press-only exit: a SHUTDOWN from INIT_FAULT does not follow this rule.
    before(NULL);
    shut_down_from(STATE_INIT_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                  "LOW in SHUTDOWN from INIT_FAULT: state %d", state_machine_state());
}

ZTEST(fsm, test_rule3_shutdown_button_short_shows_red_fast)
{
    // The table has a SHUTDOWN row for BUTTON_SHORT, so this rule must come before the table.
    shut_down_from(STATE_SLEEP);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "short press at CRITICAL: state %d",
                  state_machine_state());
    assert_red_fast_2s();

    // The exception: a SHUTDOWN from INIT_FAULT leaves on a press when the level is not CRITICAL.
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

    // Out of PAIRING, the same press starts a measurement.
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement outside PAIRING");
}

ZTEST(fsm, test_rule5_sleep_guard_waits_for_idle_measurement_pairing_and_uplink)
{
    // Measurement not idle: SLEEP_GUARD is dropped and the timer does not start again.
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

    // Measurement idle and PAIRING: SLEEP_GUARD is dropped and the timer starts again.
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

    // Measurement idle and CONNECTED with a good unsent Record: the new connection is progress,
    // so SLEEP_GUARD is dropped and the timer starts again. The fake ble_send() returns
    // -ENOTCONN, so the Record stays unsent.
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

    // Nothing was sent since the last SLEEP_GUARD, so the stalled Uplink stops holding sleep.
    process(STATE_EVENT_SLEEP_GUARD);
    zassert_equal(state_machine_state(), STATE_SLEEP_PREP,
                  "SLEEP_GUARD while CONNECTED with a stalled Uplink: state %d",
                  state_machine_state());

    // CONNECTED, and the search finds no unsent Record: SLEEP_GUARD leaves ACTIVE at once.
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

    // The BLE region gets an event that the measurement region does not use.
    process(STATE_EVENT_CONNECTION_COMPLETE);
    zassert_equal(fake_calls()->led_last.prio, LED_PRIO_BLE, "CONNECTION_COMPLETE: prio %d",
                  fake_calls()->led_last.prio);
    zassert_equal(fake_calls()->led_last.pattern, LED_PAT_TRIPLE, "pattern %d",
                  fake_calls()->led_last.pattern);

    // The measurement region gets an event that the BLE region does not use.
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement");

    // BUTTON_LONG is the only event whose result depends on measurement_busy. The measurement
    // region never uses BUTTON_LONG, so it cannot change measurement_busy for that event, and
    // the order of the two regions is not observable. The BLE region refuses the event while
    // the measurement is busy and takes it when the measurement is idle.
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
    // INIT_FAULT has no region, so its rows are the table.
    go_to(STATE_INIT_FAULT);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_INIT, "press in INIT_FAULT: state %d",
                  state_machine_state());

    // ACTIVE: the regions leave SLEEP_GUARD and BATTERY_CRITICAL alone, so the table gets them.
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

    // An event without a row is dropped.
    before(NULL);
    go_to(STATE_ACTIVE);
    process(STATE_EVENT_INIT_OK);
    zassert_equal(state_machine_state(), STATE_ACTIVE, "INIT_OK in ACTIVE: state %d",
                  state_machine_state());
}
