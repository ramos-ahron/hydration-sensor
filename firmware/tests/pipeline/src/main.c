#include "fsm/state_machine.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/task_wdt/task_wdt.h>
#include <zephyr/ztest.h>

#define PIPELINE_WAIT_MS  5000
#define FAKE_TEMP_CENTI_C 2150
#define FAKE_A_RMS        1.0f

static int afe_measure_calls;
static int pipeline_events;
static state_event_e pipeline_event;
static K_SEM_DEFINE(pipeline_done, 0, 1);

#ifdef CONFIG_TASK_WDT
#define HELD_RELOAD_MS 60000

static int held[CONFIG_TASK_WDT_CHANNELS + 1];
static size_t held_count;
#else
static int wdt_add_calls;
#endif

static void measure_and_wait(void)
{
    pipeline_measure();
    zassert_ok(k_sem_take(&pipeline_done, K_MSEC(PIPELINE_WAIT_MS)),
               "the measurement step posted no event in %d ms", PIPELINE_WAIT_MS);
    zassert_equal(pipeline_events, 1, "the measurement step posted %d events, want 1",
                  pipeline_events);
}

static void assert_drive_refused(void)
{
    const struct pipeline_result *r = pipeline_result();

    zassert_equal(afe_measure_calls, 0, "afe_measure called %d times, want 0", afe_measure_calls);
    zassert_equal(pipeline_event, STATE_EVENT_SENSOR_FAULT, "event %d, want SENSOR_FAULT",
                  pipeline_event);
    zassert_equal(r->reject, PIPELINE_REJECT_AFE, "reject %d, want PIPELINE_REJECT_AFE", r->reject);
    zassert_equal(r->temp_centi_c, INT16_MIN, "temp %d, want INT16_MIN", r->temp_centi_c);
    zassert_equal(r->a_rms_mm_s2, INT16_MIN, "a_rms %d, want INT16_MIN", r->a_rms_mm_s2);
}

#ifdef CONFIG_TASK_WDT
static void held_expired(int channel_id, void *user_data)
{
    ARG_UNUSED(channel_id);
    ARG_UNUSED(user_data);
}

static void take_all_channels(void)
{
    for (int i = 0; i < CONFIG_TASK_WDT_CHANNELS; i++) {
        const int id = task_wdt_add(HELD_RELOAD_MS, held_expired, NULL);

        zassert_true(id >= 0, "channel %d of %d: task_wdt_add returned %d", i,
                     CONFIG_TASK_WDT_CHANNELS, id);
        held[held_count++] = id;
    }

    const int extra = task_wdt_add(HELD_RELOAD_MS, held_expired, NULL);

    if (extra >= 0) {
        held[held_count++] = extra;
    }
    zassert_equal(extra, -ENOMEM, "a channel is still free: task_wdt_add returned %d", extra);
}
#endif

static void *setup(void)
{
    zassert_equal(safety_init(), 0);
    return NULL;
}

static void before(void *f)
{
    ARG_UNUSED(f);
    afe_measure_calls = 0;
    pipeline_events = 0;
    k_sem_reset(&pipeline_done);
#ifndef CONFIG_TASK_WDT
    wdt_add_calls = 0;
#endif
    safety_set_vbus_override(0);
}

static void after(void *f)
{
    ARG_UNUSED(f);
    pipeline_stop();
    safety_drive_end();
#ifdef CONFIG_TASK_WDT
    for (size_t i = 0; i < held_count; i++) {
        (void)task_wdt_delete(held[i]);
    }
    held_count = 0;
#endif
}

ZTEST_SUITE(pipeline, NULL, setup, before, after, NULL);

int afe_measure(void)
{
    afe_measure_calls++;
    return 0;
}

int afe_stop(void)
{
    return 0;
}

int sensor_get_temp(int16_t *centi_c)
{
    *centi_c = FAKE_TEMP_CENTI_C;
    return 0;
}

int sensor_get_motion(float *rms_m_s2)
{
    *rms_m_s2 = FAKE_A_RMS;
    return 0;
}

void fsm_post(state_event_e event)
{
    if (event == STATE_EVENT_BATTERY_CHANGED) {
        return;
    }
    pipeline_events++;
    pipeline_event = event;
    k_sem_give(&pipeline_done);
}

#ifndef CONFIG_TASK_WDT
int task_wdt_init(const struct device *hw_wdt)
{
    ARG_UNUSED(hw_wdt);
    return -EIO;
}

int task_wdt_add(uint32_t reload_period, task_wdt_callback_t callback, void *user_data)
{
    ARG_UNUSED(reload_period);
    ARG_UNUSED(callback);
    ARG_UNUSED(user_data);
    wdt_add_calls++;
    return -ENOMEM;
}

int task_wdt_delete(int channel_id)
{
    ARG_UNUSED(channel_id);
    return -EINVAL;
}

int task_wdt_feed(int channel_id)
{
    ARG_UNUSED(channel_id);
    return -EINVAL;
}
#endif

#ifdef CONFIG_TASK_WDT
ZTEST(pipeline, test_drive_with_watchdog)
{
    const int err = safety_drive_begin();

    zassert_equal(err, 0, "begin returned %d, want 0", err);
    safety_drive_end();
    measure_and_wait();

    zassert_equal(afe_measure_calls, 1, "afe_measure called %d times, want 1", afe_measure_calls);
    zassert_equal(pipeline_event, STATE_EVENT_ACQUIRED_SAMPLES, "event %d", pipeline_event);
    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_NONE, "reject %d",
                  pipeline_result()->reject);
    zassert_equal(pipeline_result()->temp_centi_c, FAKE_TEMP_CENTI_C, "temp %d",
                  pipeline_result()->temp_centi_c);
    take_all_channels();
}

ZTEST(pipeline, test_drive_without_free_channel)
{
    take_all_channels();

    const int err = safety_drive_begin();

    zassert_equal(err, -ENOMEM, "begin with no free channel returned %d, want -ENOMEM", err);
    measure_and_wait();
    assert_drive_refused();
}
#else
ZTEST(pipeline, test_drive_without_watchdog_init)
{
    const int err = safety_drive_begin();

    zassert_equal(err, -ENODEV, "begin after a failed init returned %d, want -ENODEV", err);
    measure_and_wait();
    assert_drive_refused();
    zassert_equal(wdt_add_calls, 0, "task_wdt_add called %d times after a failed init",
                  wdt_add_calls);
}
#endif
