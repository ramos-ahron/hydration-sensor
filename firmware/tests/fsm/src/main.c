#include "fakes.h"
#include "fsm/state_common.h"
#include "fsm/state_machine.h"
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
