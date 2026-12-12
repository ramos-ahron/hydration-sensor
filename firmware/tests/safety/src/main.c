#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "safety/safety.h"

#include <errno.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/ztest.h>

#define PERIOD_SLACK_MS 100

static int batt_events;

static void step(int mv, battery_level_e want, int want_events)
{
    const int before = batt_events;

    safety_set_batt_override((uint16_t)mv);
    zassert_equal(battery_level(), want, "mv %d: level %d, want %d", mv, battery_level(), want);
    zassert_equal(batt_events - before, want_events, "mv %d: %d events", mv, batt_events - before);
    zassert_equal(battery_mv(), mv, "mv %d: battery_mv() %d", mv, battery_mv());
}

static void *setup(void)
{
    zassert_equal(safety_init(), 0, "safety_init() failed");
    return NULL;
}

static void before(void *f)
{
    ARG_UNUSED(f);
    safety_set_batt_override(BATT_LOW_MV + BATT_MARGIN_MV);
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_ABSENT);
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
    zassert_equal(safety_init(), 0, "a second safety_init() failed");
    zassert_equal(safety_init(), 0, "a third safety_init() failed");
}

ZTEST(safety, test_reset_cause_is_the_same_after_clear)
{
    const uint32_t first = safety_reset_cause();
    uint32_t supported;

    if (hwinfo_get_supported_reset_cause(&supported) != 0) {
        ztest_test_skip();
    }
    zassert_not_equal(first, 0, "reset cause 0 on a platform that reports causes 0x%x", supported);
    (void)hwinfo_clear_reset_cause();
    zassert_equal(safety_reset_cause(), first,
                  "reset cause 0x%x after the register was cleared, want 0x%x as read at init",
                  safety_reset_cause(), first);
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

ZTEST(safety, test_critical_posts_again_at_each_periodic_check)
{
    int before;

    step(BATT_CRITICAL_MV - 1, BATTERY_LEVEL_CRITICAL, 1);
    before = batt_events;
    k_sleep(K_MSEC(BATTERY_PERIOD_MS + PERIOD_SLACK_MS));
    zassert_equal(batt_events - before, 1,
                  "CRITICAL with no change: %d events in one battery period, want 1",
                  batt_events - before);
    zassert_equal(battery_level(), BATTERY_LEVEL_CRITICAL,
                  "level %d after the period, want CRITICAL", battery_level());
}

ZTEST(safety, test_auto_restores_unknown)
{
    step(BATT_LOW_MV - 1, BATTERY_LEVEL_LOW, 1);
    const int before = batt_events;

    safety_clear_batt_override();
    zassert_true(battery_mv() < 0, "auto with no ADC: battery_mv() %d, want unknown", battery_mv());
    zassert_equal(battery_level(), BATTERY_LEVEL_LOW, "unknown reading changed the level to %d",
                  battery_level());
    zassert_equal(batt_events, before, "unknown reading posted %d events", batt_events - before);
}

ZTEST(safety, test_charging_lockout)
{
    zassert_false(safety_vbus_present(), "VBUS present with the override at absent");
    zassert_equal(safety_check(), 0, "check without VBUS returned %d, want 0", safety_check());
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_PRESENT);
    zassert_true(safety_vbus_present(), "VBUS absent with the override at present");
    zassert_equal(safety_check(), -EPERM, "check with VBUS returned %d, want -EPERM",
                  safety_check());
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_ABSENT);
    zassert_equal(safety_check(), 0, "check after VBUS left returned %d, want 0", safety_check());
}

ZTEST(safety, test_drive_begin_twice_uses_one_channel)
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
}
