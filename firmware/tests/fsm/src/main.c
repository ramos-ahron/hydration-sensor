#include "ble/packet.h"
#include "fakes.h"
#include "fsm/state_common.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "ui/led.h"
#include "uplink/uplink.h"

#include <errno.h>
#include <stdio.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#define GUARD_WAIT_MS      (SLEEP_GUARD_MS + 500)
#define INIT_EVENT_WAIT_MS 2000
#define MAX_POSTED         64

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
    zassert_equal(state_machine_state(), STATE_BOOT);
}

static void battery_changes_to(battery_level_e level)
{
    fake_battery_level_set(level);
    process(STATE_EVENT_BATTERY_CHANGED);
}

static void walk_from_idle(state_top_e target)
{
    switch (target) {
        case STATE_IDLE:
            break;
        case STATE_MEASURING:
            process(STATE_EVENT_BUTTON_SHORT);
            break;
        case STATE_PROCESSING:
            walk_from_idle(STATE_MEASURING);
            process(STATE_EVENT_ACQUIRED_SAMPLES);
            break;
        case STATE_ERROR:
            walk_from_idle(STATE_MEASURING);
            process(STATE_EVENT_SENSOR_FAULT);
            break;
        case STATE_PAIRING:
            process(STATE_EVENT_BUTTON_LONG);
            break;
        case STATE_SLEEP:
            process(STATE_EVENT_SLEEP_GUARD);
            break;
        case STATE_BOOT:
        case STATE_FAULT:
        case STATE_SHUTDOWN:
            zassert_unreachable("%d is not reached from IDLE", target);
            break;
    }
}

static void go_to(state_top_e target)
{
    switch (target) {
        case STATE_BOOT:
            break;
        case STATE_FAULT:
            process(STATE_EVENT_INIT_FAIL);
            break;
        case STATE_IDLE:
        case STATE_MEASURING:
        case STATE_PROCESSING:
        case STATE_ERROR:
        case STATE_PAIRING:
        case STATE_SLEEP:
            process(STATE_EVENT_INIT_OK);
            walk_from_idle(target);
            break;
        case STATE_SHUTDOWN:
            zassert_unreachable("use shut_down_from() to reach SHUTDOWN");
            break;
    }
    zassert_equal(state_machine_state(), target, "go_to(%d) ended in %d", target,
                  state_machine_state());
}

static void go_to_connected(state_top_e target)
{
    fake_ble_disconnect_return_set(0);
    process(STATE_EVENT_INIT_OK);
    process(STATE_EVENT_CONNECTION_COMPLETE);
    walk_from_idle(target);
    zassert_equal(state_machine_state(), target, "go_to_connected(%d) ended in %d", target,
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

static void measure_until_computed(void)
{
    go_to(STATE_PROCESSING);
    zassert_equal(fake_calls()->record_put, 0, "a Record was stored before COMPUTE_DONE");
    process(STATE_EVENT_COMPUTE_DONE);
}

static void assert_stored(const struct pipeline_result *want)
{
    const struct fake_record_put *put = &fake_calls()->record_put_last;
    struct packet pkt;

    zassert_equal(fake_calls()->record_put, 1, "record_put called %d times, want 1",
                  fake_calls()->record_put);
    zassert_false(put->sent, "the Record was stored as sent");

    const int err = packet_parse(put->rec, put->len, &pkt);

    zassert_ok(err, "the stored %zu bytes do not parse: %d", put->len, err);
    zassert_equal(pkt.reject, want->reject, "reject %u, want %d", pkt.reject, want->reject);
    zassert_equal(pkt.temp_centi_c, want->temp_centi_c, "temp %d, want %d", pkt.temp_centi_c,
                  want->temp_centi_c);
    zassert_equal(pkt.a_rms_mm_s2, want->a_rms_mm_s2, "a_rms %d, want %d", pkt.a_rms_mm_s2,
                  want->a_rms_mm_s2);
    zassert_equal(pkt.battery_mv, want->battery_mv, "battery %d mV, want %d", pkt.battery_mv,
                  want->battery_mv);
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

static void assert_state(state_top_e want, const char *after)
{
    zassert_equal(state_machine_state(), want, "%s: state %d, want %d", after,
                  state_machine_state(), want);
}

static void assert_failure_report(crash_kind_e kind, crash_init_step_e step, int err,
                                  const char *after)
{
    const struct fake_failure_record *rec = &fake_calls()->failure_last;

    zassert_equal(fake_calls()->crash_failure_record, 1,
                  "%s: crash_failure_record called %d times, want 1", after,
                  fake_calls()->crash_failure_record);
    zassert_equal(rec->kind, kind, "%s: Failure report kind %d, want %d", after, rec->kind, kind);
    zassert_equal(rec->step, step, "%s: init step %d, want %d", after, rec->step, step);
    zassert_equal(rec->err, err, "%s: err %d, want %d", after, rec->err, err);
}

static void before(void *f)
{
    ARG_UNUSED(f);

    fake_reset();
    uplink_link_lost();
    restart_init();
}

ZTEST_SUITE(fsm, NULL, NULL, before, NULL, NULL);

ZTEST(fsm, test_battery_critical_shuts_down_from_every_state)
{
    const state_top_e states[] = { STATE_BOOT,       STATE_FAULT, STATE_IDLE,    STATE_MEASURING,
                                   STATE_PROCESSING, STATE_ERROR, STATE_PAIRING, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
    }
}

ZTEST(fsm, test_shutdown_recovers_at_low_by_itself)
{
    const state_top_e states[] = { STATE_BOOT, STATE_IDLE, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        shut_down_from(states[i]);
        battery_changes_to(BATTERY_LEVEL_CRITICAL);
        zassert_equal(state_machine_state(), STATE_SHUTDOWN,
                      "CRITICAL again in SHUTDOWN from %d: state %d", states[i],
                      state_machine_state());
        battery_changes_to(BATTERY_LEVEL_LOW);
        zassert_equal(state_machine_state(), STATE_BOOT, "LOW in SHUTDOWN from %d: state %d",
                      states[i], state_machine_state());
    }
}

ZTEST(fsm, test_shutdown_from_fault_ignores_margin_ok)
{
    shut_down_from(STATE_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "LOW in SHUTDOWN from FAULT: state %d",
                  state_machine_state());
    battery_changes_to(BATTERY_LEVEL_OK);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "OK in SHUTDOWN from FAULT: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_fault_leaves_on_press)
{
    shut_down_from(STATE_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_SHUTDOWN, "LOW before the press: state %d",
                  state_machine_state());
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_BOOT, "short press at LOW: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_from_idle_after_fault_recovers_by_itself)
{
    shut_down_from(STATE_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(state_machine_state(), STATE_BOOT, "short press at LOW: state %d",
                  state_machine_state());
    shut_down_from(STATE_IDLE);
    battery_changes_to(BATTERY_LEVEL_LOW);
    zassert_equal(state_machine_state(), STATE_BOOT, "LOW in SHUTDOWN from IDLE: state %d",
                  state_machine_state());
}

ZTEST(fsm, test_shutdown_press_at_critical_flashes_red)
{
    const state_top_e states[] = { STATE_BOOT,       STATE_FAULT, STATE_IDLE,    STATE_MEASURING,
                                   STATE_PROCESSING, STATE_ERROR, STATE_PAIRING, STATE_SLEEP };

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

ZTEST(fsm, test_short_press_in_pairing_starts_no_measurement)
{
    go_to(STATE_PAIRING);
    zassert_equal(fake_calls()->ble_adv_pairing, 1, "PAIRING not entered");
    assert_led_last(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW);
    const int bonded = fake_calls()->ble_adv_bonded;

    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_IDLE, "short press in PAIRING");
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1, "PAIRING did not end");
    zassert_equal(fake_calls()->pipeline_measure, 0, "the press also started a measurement");

    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_MEASURING, "short press in IDLE");
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement outside PAIRING");
}

ZTEST(fsm, test_measure_triggers_in_pairing_start_no_measurement)
{
    go_to(STATE_PAIRING);
    process(STATE_EVENT_TIMER_TRIGGER);
    assert_state(STATE_PAIRING, "TIMER_TRIGGER in PAIRING");
    process(STATE_EVENT_AUTO_TRIGGER);
    assert_state(STATE_PAIRING, "AUTO_TRIGGER in PAIRING");
    zassert_equal(fake_calls()->pipeline_measure, 0,
                  "a measure trigger in PAIRING started %d measurements",
                  fake_calls()->pipeline_measure);
}

ZTEST(fsm, test_pairing_ends_when_a_laptop_connects_or_times_out)
{
    go_to(STATE_PAIRING);

    int bonded = fake_calls()->ble_adv_bonded;

    process(STATE_EVENT_CONNECTION_COMPLETE);
    assert_state(STATE_IDLE, "CONNECTION_COMPLETE in PAIRING");
    zassert_equal(fake_calls()->ble_adv_bonded, bonded,
                  "IDLE advertised to the bonded laptop with the link up");
    assert_led_last(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE);

    before(NULL);
    go_to(STATE_PAIRING);
    bonded = fake_calls()->ble_adv_bonded;
    process(STATE_EVENT_PAIRING_TIMEOUT);
    assert_state(STATE_IDLE, "PAIRING_TIMEOUT in PAIRING");
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1,
                  "IDLE did not advertise to the bonded laptop with no link");
}

ZTEST(fsm, test_sleep_guard_waits_while_measuring)
{
    go_to(STATE_MEASURING);
    zassert_equal(fake_calls()->pipeline_measure, 1, "no measurement");
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_MEASURING, "SLEEP_GUARD while measuring");
    zassert_false(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                  "the timer started again while measuring");
}

ZTEST(fsm, test_sleep_guard_starts_again_when_pairing_ends)
{
    go_to(STATE_PAIRING);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_PAIRING, "SLEEP_GUARD in PAIRING");
    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_IDLE, "short press in PAIRING");
    zassert_true(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                 "the timer did not start again when PAIRING ended");
}

ZTEST(fsm, test_sleep_guard_waits_once_for_an_unsent_record)
{
    fake_unsent_set(true);
    go_to_connected(STATE_IDLE);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, 1, "the Uplink did not try to send");
    fsm_timer_stop(FSM_TIMER_SLEEP_GUARD);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_IDLE, "SLEEP_GUARD while connected with an unsent Record");
    zassert_true(event_posted_within(STATE_EVENT_SLEEP_GUARD, GUARD_WAIT_MS),
                 "the timer did not start again while a Record is unsent");

    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_SLEEP, "SLEEP_GUARD while connected with a stalled Uplink");
}

ZTEST(fsm, test_sleep_guard_sleeps_when_connected_with_nothing_unsent)
{
    go_to_connected(STATE_IDLE);
    process(STATE_EVENT_TX_KICK);
    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_SLEEP, "SLEEP_GUARD while connected with no unsent Record");
}

ZTEST(fsm, test_sleep_stops_the_pipeline_and_the_radio_until_a_short_press)
{
    struct fake_calls was;

    go_to(STATE_IDLE);
    was = *fake_calls();
    process(STATE_EVENT_SLEEP_GUARD);
    assert_state(STATE_SLEEP, "SLEEP_GUARD in IDLE");
    assert_stopped_since(&was, "SLEEP_GUARD to SLEEP");
    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_BOOT, "short press in SLEEP");
}

ZTEST(fsm, test_battery_changed_in_idle_sets_the_battery_led_only)
{
    go_to(STATE_IDLE);

    const int requests = fake_calls()->led_request;
    battery_changes_to(BATTERY_LEVEL_LOW);
    assert_state(STATE_IDLE, "LOW in IDLE");
    zassert_equal(fake_calls()->led_request, requests + 1, "no battery LED request");
    assert_led_last(LED_PRIO_BATTERY, LED_YELLOW, LED_PAT_BEAT);
    zassert_equal(fake_calls()->led_last.period_ms, 5000, "period %u ms, want 5000",
                  (unsigned int)fake_calls()->led_last.period_ms);

    const int clears = fake_calls()->led_clear;
    battery_changes_to(BATTERY_LEVEL_OK);
    assert_state(STATE_IDLE, "OK in IDLE");
    zassert_equal(fake_calls()->led_clear, clears + 1, "the battery LED stayed on");
}

ZTEST(fsm, test_low_battery_beat_outside_boot_sleep_and_shutdown)
{
    const state_top_e states[] = { STATE_FAULT,      STATE_IDLE,  STATE_MEASURING,
                                   STATE_PROCESSING, STATE_ERROR, STATE_PAIRING };
    const state_top_e white_states[] = { STATE_BOOT, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(white_states); i++) {
        fake_reset();
        fake_battery_level_set(BATTERY_LEVEL_LOW);
        restart_init();
        go_to(white_states[i]);
        zassert_not_equal(fake_calls()->led_last.prio, LED_PRIO_BATTERY,
                          "entering %d at LOW requested the battery beat", white_states[i]);

        fake_reset();
        restart_init();
        go_to(white_states[i]);
        battery_changes_to(BATTERY_LEVEL_LOW);
        assert_state(white_states[i], "LOW in a white state");
        zassert_not_equal(fake_calls()->led_last.prio, LED_PRIO_BATTERY,
                          "OK to LOW in %d requested the battery beat", white_states[i]);
    }

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        fake_reset();
        fake_battery_level_set(BATTERY_LEVEL_LOW);
        restart_init();
        go_to(states[i]);

        const struct fake_led_request *led = &fake_calls()->led_last;

        zassert_true(led->prio == LED_PRIO_BATTERY
                         && led->color == LED_YELLOW
                         && led->pattern == LED_PAT_BEAT,
                     "LOW in %d: last LED prio %d color %d pattern %d, want the yellow beat",
                     states[i], led->prio, led->color, led->pattern);
    }

    before(NULL);
    shut_down_from(STATE_FAULT);
    battery_changes_to(BATTERY_LEVEL_LOW);
    assert_state(STATE_SHUTDOWN, "LOW in SHUTDOWN from FAULT");
    zassert_not_equal(fake_calls()->led_last.prio, LED_PRIO_BATTERY,
                      "LOW in SHUTDOWN requested the battery beat");
}

ZTEST(fsm, test_long_press_while_connected_opens_pairing)
{
    fake_unsent_set(true);
    go_to_connected(STATE_IDLE);
    assert_led_last(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE);

    const struct fake_calls was = *fake_calls();

    process(STATE_EVENT_BUTTON_LONG);
    assert_state(STATE_PAIRING, "long press while connected");
    zassert_equal(fake_calls()->ble_disconnect, was.ble_disconnect + 1,
                  "PAIRING dropped the link %d times, want 1",
                  fake_calls()->ble_disconnect - was.ble_disconnect);
    zassert_equal(fake_calls()->ble_adv_pairing, was.ble_adv_pairing + 1,
                  "PAIRING did not advertise to all laptops");
    assert_led_last(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, was.ble_send,
                  "the Uplink sent after PAIRING dropped the link");
}

ZTEST(fsm, test_uplink_sends_while_measuring)
{
    fake_unsent_set(true);
    go_to_connected(STATE_MEASURING);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, 1, "TX_KICK in MEASURING: %d sends, want 1",
                  fake_calls()->ble_send);
    process(STATE_EVENT_ACQUIRED_SAMPLES);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, 2, "TX_KICK in PROCESSING: %d sends, want 2",
                  fake_calls()->ble_send);
    assert_state(STATE_PROCESSING, "TX_KICK in PROCESSING");

    before(NULL);
    fake_unsent_set(true);
    go_to_connected(STATE_ERROR);
    k_msgq_purge(&fsm_msgq);
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, 1, "TX_KICK in ERROR: %d sends, want 1",
                  fake_calls()->ble_send);
}

ZTEST(fsm, test_idle_keeps_the_link_after_a_measurement)
{
    go_to_connected(STATE_IDLE);

    const struct fake_calls was = *fake_calls();

    process(STATE_EVENT_BUTTON_SHORT);
    process(STATE_EVENT_ACQUIRED_SAMPLES);
    process(STATE_EVENT_COMPUTE_DONE);
    (void)process_posted(STATE_EVENT_TX_KICK);
    assert_state(STATE_IDLE, "the stored Record");
    process(STATE_EVENT_BUTTON_SHORT);
    process(STATE_EVENT_SENSOR_FAULT);
    (void)process_posted(STATE_EVENT_TX_KICK);
    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_IDLE, "short press in ERROR");
    zassert_equal(fake_calls()->ble_disconnect, was.ble_disconnect,
                  "IDLE after a measurement dropped the link %d times",
                  fake_calls()->ble_disconnect - was.ble_disconnect);
    zassert_equal(fake_calls()->ble_adv_bonded, was.ble_adv_bonded,
                  "IDLE after a measurement advertised %d times with the link up",
                  fake_calls()->ble_adv_bonded - was.ble_adv_bonded);
}

ZTEST(fsm, test_link_lost_advertises_to_the_bonded_laptop_again)
{
    go_to_connected(STATE_IDLE);

    int bonded = fake_calls()->ble_adv_bonded;

    process(STATE_EVENT_LINK_LOST);
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1, "LINK_LOST in IDLE: %d adverts, want 1",
                  fake_calls()->ble_adv_bonded - bonded);

    process(STATE_EVENT_CONNECTION_COMPLETE);
    process(STATE_EVENT_BUTTON_SHORT);
    k_msgq_purge(&fsm_msgq);
    bonded = fake_calls()->ble_adv_bonded;
    process(STATE_EVENT_LINK_LOST);
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1,
                  "LINK_LOST in MEASURING: %d adverts, want 1",
                  fake_calls()->ble_adv_bonded - bonded);
    assert_state(STATE_MEASURING, "LINK_LOST in MEASURING");
}

ZTEST(fsm, test_long_press_while_measuring_is_ignored)
{
    const state_top_e states[] = { STATE_MEASURING, STATE_PROCESSING, STATE_ERROR };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        go_to_connected(states[i]);

        const struct fake_calls was = *fake_calls();

        process(STATE_EVENT_BUTTON_LONG);
        zassert_equal(state_machine_state(), states[i], "long press in %d: state %d", states[i],
                      state_machine_state());
        zassert_equal(fake_calls()->ble_adv_pairing, was.ble_adv_pairing,
                      "a long press in %d opened pairing", states[i]);
        zassert_equal(fake_calls()->ble_disconnect, was.ble_disconnect,
                      "a long press in %d dropped the link", states[i]);
        zassert_equal(fake_calls()->ble_adv_bonded, was.ble_adv_bonded,
                      "a long press in %d advertised", states[i]);
    }
}

ZTEST(fsm, test_released_link_resumes_advertising_only_with_the_radio_on)
{
    const state_top_e radio_on[] = { STATE_IDLE, STATE_MEASURING, STATE_PROCESSING, STATE_ERROR,
                                     STATE_PAIRING };
    const state_top_e radio_off[] = { STATE_BOOT, STATE_FAULT, STATE_SLEEP };

    for (size_t i = 0; i < ARRAY_SIZE(radio_on); i++) {
        before(NULL);
        go_to(radio_on[i]);

        const int resumed = fake_calls()->ble_adv_resume;

        process(STATE_EVENT_LINK_RELEASED);
        zassert_equal(fake_calls()->ble_adv_resume, resumed + 1,
                      "LINK_RELEASED in %d: %d resumes, want 1", radio_on[i],
                      fake_calls()->ble_adv_resume - resumed);
        assert_state(radio_on[i], "LINK_RELEASED with the radio on");
    }
    for (size_t i = 0; i < ARRAY_SIZE(radio_off); i++) {
        before(NULL);
        go_to(radio_off[i]);
        process(STATE_EVENT_LINK_RELEASED);
        zassert_equal(fake_calls()->ble_adv_resume, 0, "LINK_RELEASED in %d resumed advertising",
                      radio_off[i]);
        assert_state(radio_off[i], "LINK_RELEASED with the radio off");
    }
    before(NULL);
    shut_down_from(STATE_IDLE);
    process(STATE_EVENT_LINK_RELEASED);
    zassert_equal(fake_calls()->ble_adv_resume, 0, "LINK_RELEASED in SHUTDOWN resumed advertising");
}

ZTEST(fsm, test_link_lost_in_pairing_keeps_pairing_advertising)
{
    go_to(STATE_PAIRING);
    zassert_equal(fake_calls()->ble_adv_pairing, 1, "PAIRING not entered");

    const int bonded = fake_calls()->ble_adv_bonded;

    process(STATE_EVENT_LINK_LOST);
    zassert_equal(fake_calls()->ble_adv_bonded, bonded,
                  "LINK_LOST in PAIRING advertised to the bonded laptop");
    process(STATE_EVENT_BUTTON_SHORT);
    zassert_equal(fake_calls()->ble_adv_bonded, bonded + 1,
                  "the press after LINK_LOST did not end PAIRING");
    zassert_equal(fake_calls()->pipeline_measure, 0, "the press in PAIRING started a measurement");
}

ZTEST(fsm, test_connect_queued_behind_pairing_keeps_pairing)
{
    fake_unsent_set(true);
    fake_ble_disconnect_return_set(0);
    go_to(STATE_PAIRING);

    const struct fake_calls was = *fake_calls();

    process(STATE_EVENT_CONNECTION_COMPLETE);
    assert_state(STATE_PAIRING, "CONNECTION_COMPLETE of the link PAIRING dropped");
    process(STATE_EVENT_TX_KICK);
    zassert_equal(fake_calls()->ble_send, was.ble_send, "the Uplink sent on the dropped link");
    process(STATE_EVENT_LINK_LOST);
    assert_state(STATE_PAIRING, "LINK_LOST of the dropped link");
    zassert_equal(fake_calls()->ble_adv_bonded, was.ble_adv_bonded,
                  "LINK_LOST in PAIRING advertised to the bonded laptop");
    process(STATE_EVENT_CONNECTION_COMPLETE);
    assert_state(STATE_IDLE, "CONNECTION_COMPLETE after the dropped link is gone");
}

ZTEST(fsm, test_connection_outside_the_radio_states_is_dropped)
{
    const state_top_e states[] = { STATE_BOOT, STATE_FAULT, STATE_SLEEP, STATE_SHUTDOWN };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        fake_unsent_set(true);
        if (states[i] == STATE_SHUTDOWN) {
            shut_down_from(STATE_IDLE);
        } else {
            go_to(states[i]);
        }

        const struct fake_calls was = *fake_calls();

        process(STATE_EVENT_CONNECTION_COMPLETE);
        zassert_equal(state_machine_state(), states[i], "CONNECTION_COMPLETE in %d: state %d",
                      states[i], state_machine_state());
        zassert_equal(fake_calls()->ble_disconnect, was.ble_disconnect + 1,
                      "CONNECTION_COMPLETE in %d did not drop the link", states[i]);
        process(STATE_EVENT_TX_KICK);
        zassert_equal(fake_calls()->ble_send, was.ble_send, "the Uplink sent in %d", states[i]);
    }
}

ZTEST(fsm, test_link_lost_outside_the_radio_states_does_not_advertise)
{
    const state_top_e states[] = { STATE_BOOT, STATE_FAULT, STATE_SLEEP, STATE_SHUTDOWN };

    for (size_t i = 0; i < ARRAY_SIZE(states); i++) {
        before(NULL);
        if (states[i] == STATE_SHUTDOWN) {
            shut_down_from(STATE_IDLE);
        } else {
            go_to(states[i]);
        }

        const int bonded = fake_calls()->ble_adv_bonded;

        process(STATE_EVENT_LINK_LOST);
        zassert_equal(fake_calls()->ble_adv_bonded, bonded, "LINK_LOST in %d advertised",
                      states[i]);
    }
}

ZTEST(fsm, test_press_in_fault_restarts_boot)
{
    fake_reset_cause_set(RESET_WATCHDOG);
    restart_init();
    zassert_equal(fake_calls()->crash_init_cause_last, RESET_WATCHDOG,
                  "power-up BOOT gave the crash module cause 0x%x, want RESET_WATCHDOG",
                  fake_calls()->crash_init_cause_last);
    go_to(STATE_FAULT);
    assert_failure_report(CRASH_KIND_INIT_FAIL, CRASH_INIT_STEP_NONE, 0, "INIT_FAIL in BOOT");
    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_BOOT, "press in FAULT");
    zassert_equal(fake_calls()->crash_init_cause_last, 0,
                  "BOOT after FAULT gave the crash module cause 0x%x, want 0",
                  fake_calls()->crash_init_cause_last);
}

ZTEST(fsm, test_init_ok_in_idle_is_ignored)
{
    go_to(STATE_IDLE);
    process(STATE_EVENT_INIT_OK);
    assert_state(STATE_IDLE, "INIT_OK in IDLE");
}

ZTEST(fsm, test_stored_result_is_an_unsent_record_and_kicks_the_uplink)
{
    const struct pipeline_result r = {
        .reject = PIPELINE_REJECT_NONE,
        .temp_centi_c = 2150,
        .a_rms_mm_s2 = 1200,
        .battery_mv = 3700,
    };

    fake_pipeline_result_set(&r);
    measure_until_computed();
    assert_state(STATE_IDLE, "COMPUTE_DONE with the Record stored");
    zassert_true(process_posted(STATE_EVENT_TX_KICK), "no TX_KICK after the Record was stored");
    assert_stored(&r);
    assert_state(STATE_IDLE, "the stored Record");
}

ZTEST(fsm, test_sensor_fault_stores_a_reject_and_kicks_the_uplink)
{
    const struct pipeline_result r = {
        .reject = PIPELINE_REJECT_AFE,
        .temp_centi_c = INT16_MIN,
        .a_rms_mm_s2 = INT16_MIN,
        .battery_mv = INT16_MIN,
    };

    fake_pipeline_result_set(&r);
    go_to(STATE_ERROR);
    assert_led_last(LED_PRIO_FAULT, LED_RED, LED_PAT_SLOW);
    assert_failure_report(CRASH_KIND_SENSOR_FAULT, CRASH_INIT_STEP_NONE, 0, "SENSOR_FAULT");
    zassert_true(process_posted(STATE_EVENT_TX_KICK), "no TX_KICK after the Reject was stored");
    assert_stored(&r);

    const int clears = fake_calls()->led_clear_all;

    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_IDLE, "short press in ERROR");
    zassert_equal(fake_calls()->led_clear_all, clears + 1, "the press did not clear the red LED");
    zassert_equal(fake_calls()->pipeline_measure, 1, "the press also started a measurement");
}

ZTEST(fsm, test_write_error_shows_the_storage_led_until_a_press)
{
    fake_record_put_return_set(-EIO);
    measure_until_computed();
    assert_state(STATE_ERROR, "COMPUTE_DONE with a write error");
    zassert_false(process_posted(STATE_EVENT_TX_KICK), "TX_KICK for a Record that was not stored");
    zassert_equal(fake_calls()->record_put, 1, "record_put called %d times, want 1",
                  fake_calls()->record_put);
    assert_led_last(LED_PRIO_STORAGE, LED_YELLOW, LED_PAT_SLOW);
    assert_failure_report(CRASH_KIND_WRITE_ERROR, CRASH_INIT_STEP_NONE, 0, "WRITE_ERROR");
    assert_state(STATE_ERROR, "a write error");

    const int clears = fake_calls()->led_clear_all;

    process(STATE_EVENT_BUTTON_SHORT);
    assert_state(STATE_IDLE, "short press in ERROR");
    zassert_equal(fake_calls()->led_clear_all, clears + 1,
                  "the press did not clear the storage LED");
    zassert_equal(fake_calls()->pipeline_measure, 1, "the press also started a measurement");
}

ZTEST(fsm, test_init_posts_init_fail_when_a_module_fails)
{
    const struct {
        int record_init_err;
        int afe_init_err;
        crash_init_step_e step;
    } cases[] = { { -EIO, 0, CRASH_INIT_STEP_RECORD }, { 0, -EIO, CRASH_INIT_STEP_AFE } };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        fake_reset();
        fake_record_init_return_set(cases[i].record_init_err);
        fake_afe_init_return_set(cases[i].afe_init_err);
        restart_init();
        zassert_true(event_posted_within(STATE_EVENT_INIT_FAIL, INIT_EVENT_WAIT_MS),
                     "record_init %d, afe_init %d: no INIT_FAIL within %d ms",
                     cases[i].record_init_err, cases[i].afe_init_err, INIT_EVENT_WAIT_MS);
        process(STATE_EVENT_INIT_FAIL);
        assert_state(STATE_FAULT, "INIT_FAIL");
        assert_failure_report(CRASH_KIND_INIT_FAIL, cases[i].step, -EIO, "INIT_FAIL");
    }
}

ZTEST(fsm, test_init_ok_when_the_crash_copy_fails)
{
    fake_reset();
    fake_crash_init_return_set(-EIO);
    restart_init();
    zassert_equal(fake_calls()->crash_init, 1, "crash_init called %d times, want 1",
                  fake_calls()->crash_init);
    zassert_true(event_posted_within(STATE_EVENT_INIT_OK, INIT_EVENT_WAIT_MS),
                 "crash_init returned -EIO: no INIT_OK within %d ms", INIT_EVENT_WAIT_MS);
}

ZTEST(fsm, test_init_treats_an_afe_without_support_as_ok)
{
    fake_afe_init_return_set(-ENOTSUP);
    restart_init();
    zassert_true(event_posted_within(STATE_EVENT_INIT_OK, INIT_EVENT_WAIT_MS),
                 "afe_init returned -ENOTSUP: no INIT_OK within %d ms", INIT_EVENT_WAIT_MS);
}
