#include "bioz/bioz.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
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
#define FAKE_A_RMS        0.25f
#define FAKE_A_RMS_MM_S2  250
#define FAKE_BATTERY_MV   3700
#define BIOZ_STEPS        4

static int afe_measure_calls;
static int afe_measure_err;
static int afe_stop_calls;
static int bioz_calls;
static int bioz_fit_err;
static int sampling_begins;
static int sampling_ends;
static bool sampling_during_sweep;
static float fake_rms_m_s2;
static int fake_motion_err;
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

static void step_and_wait(void (*step)(void), const char *name)
{
    pipeline_events = 0;
    k_sem_reset(&pipeline_done);
    step();
    zassert_ok(k_sem_take(&pipeline_done, K_MSEC(PIPELINE_WAIT_MS)), "%s posted no event in %d ms",
               name, PIPELINE_WAIT_MS);
    zassert_equal(pipeline_events, 1, "%s posted %d events, want 1", name, pipeline_events);
}

static void measure_and_wait(void)
{
    step_and_wait(pipeline_measure, "the measurement step");
}

static void process_and_wait(void)
{
    step_and_wait(pipeline_process, "the processing step");
}

static void assert_reject_without_values(pipeline_reject_e reject, state_event_e event)
{
    const struct pipeline_result *r = pipeline_result();

    zassert_equal(afe_measure_calls, 0, "afe_measure called %d times, want 0", afe_measure_calls);
    zassert_equal(sampling_begins, 0, "motion sampling started %d times without a sweep, want 0",
                  sampling_begins);
    zassert_equal(pipeline_event, event, "event %d, want %d", pipeline_event, event);
    zassert_equal(r->reject, reject, "reject %d, want %d", r->reject, reject);
    zassert_equal(r->temp_centi_c, INT16_MIN, "temp %d, want INT16_MIN", r->temp_centi_c);
    zassert_equal(r->a_rms_mm_s2, INT16_MIN, "a_rms %d, want INT16_MIN", r->a_rms_mm_s2);
    zassert_equal(r->battery_mv, INT16_MIN, "battery %d mV, want INT16_MIN", r->battery_mv);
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
    afe_measure_err = 0;
    afe_stop_calls = 0;
    bioz_calls = 0;
    bioz_fit_err = 0;
    sampling_begins = 0;
    sampling_ends = 0;
    sampling_during_sweep = false;
    fake_rms_m_s2 = FAKE_A_RMS;
    fake_motion_err = 0;
    pipeline_events = 0;
    k_sem_reset(&pipeline_done);
#ifndef CONFIG_TASK_WDT
    wdt_add_calls = 0;
#endif
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_ABSENT);
    safety_set_batt_override(FAKE_BATTERY_MV);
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
    sampling_during_sweep = sampling_begins == 1 && sampling_ends == 0;
    return afe_measure_err;
}

int afe_stop(void)
{
    afe_stop_calls++;
    return 0;
}

int sensor_get_temp(int16_t *centi_c)
{
    *centi_c = FAKE_TEMP_CENTI_C;
    return 0;
}

int sensor_sampling_begin(k_timeout_t timeout)
{
    ARG_UNUSED(timeout);
    sampling_begins++;
    return 0;
}

int sensor_sampling_end_wait(float *rms_m_s2)
{
    sampling_ends++;
    if (fake_motion_err != 0) {
        return fake_motion_err;
    }
    *rms_m_s2 = fake_rms_m_s2;
    return 0;
}

int bioz_calibrate(void)
{
    bioz_calls++;
    return 0;
}

int bioz_fit(void)
{
    bioz_calls++;
    return bioz_fit_err;
}

int bioz_quality(void)
{
    bioz_calls++;
    return 0;
}

int bioz_score(void)
{
    bioz_calls++;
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

ZTEST(pipeline, test_measure_while_charging_is_a_charging_reject)
{
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_PRESENT);
    measure_and_wait();
    assert_reject_without_values(PIPELINE_REJECT_CHARGING, STATE_EVENT_ACQUIRED_SAMPLES);
}

ZTEST(pipeline, test_process_keeps_an_earlier_reject)
{
    safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_PRESENT);
    measure_and_wait();
    process_and_wait();

    zassert_equal(pipeline_event, STATE_EVENT_COMPUTE_DONE, "event %d, want COMPUTE_DONE",
                  pipeline_event);
    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_CHARGING,
                  "reject %d after processing a charging Reject, want PIPELINE_REJECT_CHARGING",
                  pipeline_result()->reject);
    zassert_equal(bioz_calls, 0, "%d bioz steps ran on a Reject, want 0", bioz_calls);
}

#ifdef CONFIG_TASK_WDT
ZTEST(pipeline, test_drive_with_watchdog)
{
    const struct pipeline_result *r = pipeline_result();
    const int err = safety_drive_begin();

    zassert_equal(err, 0, "begin returned %d, want 0", err);
    safety_drive_end();
    measure_and_wait();

    zassert_equal(afe_measure_calls, 1, "afe_measure called %d times, want 1", afe_measure_calls);
    zassert_equal(pipeline_event, STATE_EVENT_ACQUIRED_SAMPLES, "event %d, want ACQUIRED_SAMPLES",
                  pipeline_event);
    zassert_equal(r->reject, PIPELINE_REJECT_NONE, "reject %d, want none", r->reject);
    zassert_equal(r->temp_centi_c, FAKE_TEMP_CENTI_C, "temp %d, want %d", r->temp_centi_c,
                  FAKE_TEMP_CENTI_C);
    zassert_equal(r->a_rms_mm_s2, FAKE_A_RMS_MM_S2, "a_rms %d mm/s^2 from 0.25 m/s^2, want %d",
                  r->a_rms_mm_s2, FAKE_A_RMS_MM_S2);
    zassert_equal(r->battery_mv, FAKE_BATTERY_MV, "battery %d mV, want %d", r->battery_mv,
                  FAKE_BATTERY_MV);
    take_all_channels();
}

ZTEST(pipeline, test_drive_without_free_channel)
{
    take_all_channels();

    const int err = safety_drive_begin();

    zassert_equal(err, -ENOMEM, "begin with no free channel returned %d, want -ENOMEM", err);
    measure_and_wait();
    assert_reject_without_values(PIPELINE_REJECT_AFE, STATE_EVENT_SENSOR_FAULT);
}

ZTEST(pipeline, test_afe_failure_stops_the_afe_and_rejects)
{
    const struct pipeline_result *r = pipeline_result();

    afe_measure_err = -EIO;
    measure_and_wait();

    zassert_equal(afe_measure_calls, 1, "afe_measure called %d times, want 1", afe_measure_calls);
    zassert_equal(afe_stop_calls, 1, "afe_stop called %d times after a failed measure, want 1",
                  afe_stop_calls);
    zassert_true(sampling_begins == 1 && sampling_ends == 1,
                 "motion sampling began %d and ended %d times around a failed sweep, want 1 and 1",
                 sampling_begins, sampling_ends);
    zassert_equal(pipeline_event, STATE_EVENT_SENSOR_FAULT, "event %d, want SENSOR_FAULT",
                  pipeline_event);
    zassert_equal(r->reject, PIPELINE_REJECT_AFE, "reject %d, want PIPELINE_REJECT_AFE", r->reject);
    zassert_equal(r->temp_centi_c, INT16_MIN, "temp %d on an AFE Reject, want INT16_MIN",
                  r->temp_centi_c);
    zassert_equal(r->a_rms_mm_s2, INT16_MIN, "a_rms %d on an AFE Reject, want INT16_MIN",
                  r->a_rms_mm_s2);
    zassert_equal(r->battery_mv, INT16_MIN, "battery %d mV on an AFE Reject, want INT16_MIN",
                  r->battery_mv);
    take_all_channels();
}

ZTEST(pipeline, test_math_success_keeps_no_reject)
{
    measure_and_wait();
    process_and_wait();

    zassert_equal(pipeline_event, STATE_EVENT_COMPUTE_DONE, "event %d, want COMPUTE_DONE",
                  pipeline_event);
    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_NONE, "reject %d, want none",
                  pipeline_result()->reject);
    zassert_equal(bioz_calls, BIOZ_STEPS, "%d bioz steps ran, want %d", bioz_calls, BIOZ_STEPS);
}

ZTEST(pipeline, test_math_failure_is_a_math_reject)
{
    bioz_fit_err = -EDOM;
    measure_and_wait();
    process_and_wait();

    zassert_equal(pipeline_event, STATE_EVENT_COMPUTE_DONE, "event %d, want COMPUTE_DONE",
                  pipeline_event);
    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_MATH,
                  "reject %d after bioz_fit returned -EDOM, want PIPELINE_REJECT_MATH",
                  pipeline_result()->reject);
    zassert_equal(bioz_calls, 2, "%d bioz steps ran after bioz_fit failed, want 2", bioz_calls);
}

ZTEST(pipeline, test_math_step_without_support_is_not_a_reject)
{
    bioz_fit_err = -ENOTSUP;
    measure_and_wait();
    process_and_wait();

    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_NONE,
                  "reject %d after bioz_fit returned -ENOTSUP, want none",
                  pipeline_result()->reject);
    zassert_equal(bioz_calls, BIOZ_STEPS, "%d bioz steps ran, want %d", bioz_calls, BIOZ_STEPS);
}
ZTEST(pipeline, test_motion_sampling_covers_the_sweep)
{
    measure_and_wait();

    zassert_true(sampling_during_sweep, "motion sampling was not running during afe_measure");
    zassert_equal(sampling_ends, 1, "motion sampling ended %d times, want 1", sampling_ends);
    take_all_channels();
}

ZTEST(pipeline, test_motion_at_the_limit_is_accepted)
{
    const struct pipeline_result *r = pipeline_result();

    fake_rms_m_s2 = MOTION_REJECT_MM_S2 / 1000.0f;
    measure_and_wait();

    zassert_equal(r->reject, PIPELINE_REJECT_NONE, "reject %d at a_rms %d mm/s^2, want none",
                  r->reject, r->a_rms_mm_s2);
    zassert_equal(r->a_rms_mm_s2, MOTION_REJECT_MM_S2, "a_rms %d mm/s^2, want %d", r->a_rms_mm_s2,
                  MOTION_REJECT_MM_S2);
    take_all_channels();
}

ZTEST(pipeline, test_motion_above_the_limit_is_a_motion_reject)
{
    const struct pipeline_result *r = pipeline_result();

    fake_rms_m_s2 = (MOTION_REJECT_MM_S2 + 1) / 1000.0f;
    measure_and_wait();

    zassert_equal(pipeline_event, STATE_EVENT_ACQUIRED_SAMPLES, "event %d, want ACQUIRED_SAMPLES",
                  pipeline_event);
    zassert_equal(r->reject, PIPELINE_REJECT_MOTION,
                  "reject %d at a_rms %d mm/s^2, want PIPELINE_REJECT_MOTION", r->reject,
                  r->a_rms_mm_s2);
    zassert_equal(r->a_rms_mm_s2, MOTION_REJECT_MM_S2 + 1, "a_rms %d mm/s^2, want %d",
                  r->a_rms_mm_s2, MOTION_REJECT_MM_S2 + 1);
    zassert_equal(r->temp_centi_c, FAKE_TEMP_CENTI_C, "temp %d on a motion Reject, want %d",
                  r->temp_centi_c, FAKE_TEMP_CENTI_C);
    zassert_equal(r->battery_mv, FAKE_BATTERY_MV, "battery %d mV on a motion Reject, want %d",
                  r->battery_mv, FAKE_BATTERY_MV);
    take_all_channels();
}

ZTEST(pipeline, test_process_keeps_a_motion_reject)
{
    fake_rms_m_s2 = (MOTION_REJECT_MM_S2 + 1) / 1000.0f;
    measure_and_wait();
    process_and_wait();

    zassert_equal(pipeline_result()->reject, PIPELINE_REJECT_MOTION,
                  "reject %d after processing a motion Reject, want PIPELINE_REJECT_MOTION",
                  pipeline_result()->reject);
    zassert_equal(bioz_calls, 0, "%d bioz steps ran on a motion Reject, want 0", bioz_calls);
    take_all_channels();
}

ZTEST(pipeline, test_motion_without_a_reading_is_not_a_reject)
{
    const struct pipeline_result *r = pipeline_result();

    fake_motion_err = -ENODEV;
    measure_and_wait();

    zassert_equal(r->reject, PIPELINE_REJECT_NONE, "reject %d with no accelerometer, want none",
                  r->reject);
    zassert_equal(r->a_rms_mm_s2, INT16_MIN, "a_rms %d with no accelerometer, want INT16_MIN",
                  r->a_rms_mm_s2);
    zassert_equal(r->temp_centi_c, FAKE_TEMP_CENTI_C, "temp %d, want %d", r->temp_centi_c,
                  FAKE_TEMP_CENTI_C);
    take_all_channels();
}
#else
ZTEST(pipeline, test_drive_without_watchdog_init)
{
    const int err = safety_drive_begin();

    zassert_equal(err, -ENODEV, "begin after a failed init returned %d, want -ENODEV", err);
    measure_and_wait();
    assert_reject_without_values(PIPELINE_REJECT_AFE, STATE_EVENT_SENSOR_FAULT);
    zassert_equal(wdt_add_calls, 0, "task_wdt_add called %d times after a failed init",
                  wdt_add_calls);
}
#endif
