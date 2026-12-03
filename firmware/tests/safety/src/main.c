#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"

#include <errno.h>

#include <zephyr/ztest.h>

static int batt_events;

static void step(int mv, battery_level_e want, int want_events)
{
    const int before = batt_events;

    safety_set_batt_override(mv);
    zassert_equal(battery_level(), want, "mv %d: level %d, want %d", mv, battery_level(), want);
    zassert_equal(batt_events - before, want_events, "mv %d: %d events", mv, batt_events - before);
    zassert_equal(battery_mv(), mv);
}

static void *setup(void)
{
    zassert_equal(safety_init(), 0);
    return NULL;
}

static void before(void *f)
{
    ARG_UNUSED(f);
    safety_set_batt_override(BATT_LOW_MV + BATT_MARGIN_MV);
    safety_set_vbus_override(0);
}

ZTEST_SUITE(safety, NULL, setup, before, NULL, NULL);

void fsm_post(state_event_e event)
{
    if (event == STATE_EVENT_BATTERY_CHANGED) {
        batt_events++;
    }
}

ZTEST(safety, test_init_idempotent)
{
    zassert_equal(safety_init(), 0);
    zassert_equal(safety_init(), 0);
}

ZTEST(safety, test_low_hysteresis)
{
    step(BATT_LOW_MV, BATTERY_LEVEL_OK, 0);
    step(BATT_LOW_MV - 1, BATTERY_LEVEL_LOW, 1);
    step(BATT_LOW_MV + BATT_MARGIN_MV - 1, BATTERY_LEVEL_LOW, 0);
    step(BATT_LOW_MV + BATT_MARGIN_MV, BATTERY_LEVEL_OK, 1);
}

ZTEST(safety, test_critical_hysteresis)
{
    step(BATT_CRITICAL_MV, BATTERY_LEVEL_LOW, 1);
    step(BATT_CRITICAL_MV - 1, BATTERY_LEVEL_CRITICAL, 1);
    step(BATT_CRITICAL_MV + BATT_MARGIN_MV - 1, BATTERY_LEVEL_CRITICAL, 0);
    step(BATT_CRITICAL_MV + BATT_MARGIN_MV, BATTERY_LEVEL_LOW, 1);
}

ZTEST(safety, test_critical_to_ok)
{
    step(BATT_CRITICAL_MV - 1, BATTERY_LEVEL_CRITICAL, 1);
    step(BATT_LOW_MV + BATT_MARGIN_MV - 1, BATTERY_LEVEL_LOW, 1);
    step(BATT_CRITICAL_MV - 1, BATTERY_LEVEL_CRITICAL, 1);
    step(BATT_LOW_MV + BATT_MARGIN_MV, BATTERY_LEVEL_OK, 1);
}

ZTEST(safety, test_auto_restores_unknown)
{
    step(BATT_LOW_MV - 1, BATTERY_LEVEL_LOW, 1);
    const int before = batt_events;

    safety_set_batt_override(-1);
    zassert_true(battery_mv() < 0);
    zassert_equal(battery_level(), BATTERY_LEVEL_LOW);
    zassert_equal(batt_events, before);
}

ZTEST(safety, test_charging_lockout)
{
    zassert_false(safety_vbus_present());
    zassert_equal(safety_check(), 0);
    safety_set_vbus_override(1);
    zassert_true(safety_vbus_present());
    zassert_equal(safety_check(), -EPERM);
    safety_set_vbus_override(0);
    zassert_equal(safety_check(), 0);
}

ZTEST(safety, test_drive_watchdog_smoke)
{
    safety_drive_feed();
    safety_drive_end();
    for (int i = 0; i < 2 * CONFIG_TASK_WDT_CHANNELS; i++) {
        int err = safety_drive_begin();

        zassert_equal(err, 0, "loop %d: first begin returned %d", i, err);
        err = safety_drive_begin();
        zassert_equal(err, 0, "loop %d: second begin returned %d", i, err);
        safety_drive_feed();
        safety_drive_end();
        safety_drive_end();
    }
    (void)safety_reset_was_watchdog();
}
