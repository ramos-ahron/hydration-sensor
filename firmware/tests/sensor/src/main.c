#include "hs/thresholds.h"
#include "sensors/sensor.h"

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/ztest.h>
ZTEST_SUITE(sensor_motion, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(sensor_temp, NULL, NULL, NULL, NULL, NULL);

static void before(void *f)
{
    ARG_UNUSED(f);
    sensor_set_override(NULL);
}
ZTEST_SUITE(sensor_io, NULL, NULL, before, NULL, NULL);

static struct sensor_motion motion_of(const float (*a)[SENSOR_AXES], size_t n)
{
    struct sensor_motion m;

    sensor_motion_reset(&m);
    for (size_t i = 0; i < n; i++) {
        sensor_motion_add(&m, a[i]);
    }
    return m;
}

static float motion_rms_of(const float (*a)[SENSOR_AXES], size_t n)
{
    const struct sensor_motion m = motion_of(a, n);

    return sensor_motion_rms(&m);
}

ZTEST(sensor_motion, test_constant_is_zero)
{
    const float a[4][3] = { { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 } };

    zassert_within(motion_rms_of(a, 4), 0.0f, 1e-6f, "4 equal samples: a_rms %f, want 0",
                   (double)motion_rms_of(a, 4));
}

ZTEST(sensor_motion, test_empty_is_nan)
{
    const float a[1][3] = { { 0 } };

    zassert_true(isnan(motion_rms_of(a, 0)), "0 samples: a_rms %f, want NaN",
                 (double)motion_rms_of(a, 0));
}

ZTEST(sensor_motion, test_alternating)
{
    const float a[4][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { -1, 0, 0 } };

    zassert_within(motion_rms_of(a, 4), 1.0f, 1e-6f, "x = +1, -1, +1, -1: a_rms %f, want 1",
                   (double)motion_rms_of(a, 4));
}

ZTEST(sensor_motion, test_gravity_offset_cancels)
{
    const float a[4][3] = { { 1, 0, 9.81f }, { -1, 0, 9.81f }, { 1, 0, 9.81f }, { -1, 0, 9.81f } };

    zassert_within(motion_rms_of(a, 4), 1.0f, 1e-4f, "x = +-1 on 9.81 z: a_rms %f, want 1",
                   (double)motion_rms_of(a, 4));
}

ZTEST(sensor_motion, test_three_axis)
{
    const float a[2][3] = { { 1, 1, 1 }, { 3, 5, 7 } };

    zassert_within(motion_rms_of(a, 2), sqrtf(14.0f), 1e-5f,
                   "(1, 1, 1) and (3, 5, 7): a_rms %f, want sqrt(14)", (double)motion_rms_of(a, 2));
}

ZTEST(sensor_motion, test_equal_samples_are_stuck)
{
    const float a[4][3] = { { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 } };
    const struct sensor_motion m = motion_of(a, 4);

    zassert_true(sensor_motion_stuck(&m), "4 equal samples: not stuck, want stuck");
}

ZTEST(sensor_motion, test_one_different_sample_is_not_stuck)
{
    const float a[4][3] = { { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3.001f }, { 1, 2, 3 } };
    const struct sensor_motion m = motion_of(a, 4);

    zassert_false(sensor_motion_stuck(&m), "z = 3, 3, 3.001, 3: stuck, want not stuck");
}

ZTEST(sensor_temp, test_temp_rounds_to_the_nearest_centi_degree)
{
    static const struct {
        int32_t val1;
        int32_t val2_micro;
        int16_t want;
    } cases[] = {
        { 25, 0, 2500 },        { 25, 4999, 2500 },        { 25, 5000, 2501 },
        { -25, -4999, -2500 },  { -25, -5000, -2501 },     { 0, -5000, -1 },
        { 327, 670000, 32767 }, { -327, -670000, -32767 },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        int16_t centi_c = 0;
        const int err = sensor_temp_centi_c(cases[i].val1, cases[i].val2_micro, &centi_c);

        zassert_ok(err, "temp %d + %d/1e6 returned %d, want 0", cases[i].val1, cases[i].val2_micro,
                   err);
        zassert_equal(centi_c, cases[i].want, "temp %d + %d/1e6 gave %d, want %d", cases[i].val1,
                      cases[i].val2_micro, centi_c, cases[i].want);
    }
}

ZTEST(sensor_temp, test_temp_outside_int16_is_an_error)
{
    static const struct {
        int32_t val1;
        int32_t val2_micro;
    } cases[] = {
        { 327, 680000 },
        { -327, -680000 },
        { 400, 0 },
        { INT32_MAX, 0 },
        { INT32_MIN, 0 },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        int16_t centi_c = 7;
        const int err = sensor_temp_centi_c(cases[i].val1, cases[i].val2_micro, &centi_c);

        zassert_equal(err, -EIO, "temp %d + %d/1e6 returned %d, want -EIO", cases[i].val1,
                      cases[i].val2_micro, err);
        zassert_equal(centi_c, 7, "temp %d + %d/1e6 wrote %d on failure, want it untouched",
                      cases[i].val1, cases[i].val2_micro, centi_c);
    }
}

ZTEST(sensor_motion, test_sampling_keeps_going_below_the_window)
{
    zassert_false(sensor_sampling_done(ACCEL_WINDOW_SAMPLES - 1, true),
                  "%d samples with a stop request: done, want to keep sampling",
                  ACCEL_WINDOW_SAMPLES - 1);
}

ZTEST(sensor_motion, test_sampling_stops_at_the_window_on_request)
{
    zassert_true(sensor_sampling_done(ACCEL_WINDOW_SAMPLES, true),
                 "%d samples with a stop request: not done, want done", ACCEL_WINDOW_SAMPLES);
}

ZTEST(sensor_motion, test_sampling_keeps_going_until_a_stop_request)
{
    zassert_false(sensor_sampling_done(ACCEL_MAX_SAMPLES - 1, false),
                  "%d samples without a stop request: done, want to keep sampling",
                  ACCEL_MAX_SAMPLES - 1);
}

ZTEST(sensor_motion, test_sampling_stops_at_the_bound)
{
    zassert_true(sensor_sampling_done(ACCEL_MAX_SAMPLES, false),
                 "%d samples without a stop request: not done, want done", ACCEL_MAX_SAMPLES);
}

ZTEST(sensor_io, test_overrides)
{
    float rms = 0.0f;
    int16_t t = 0;
    int err;
    struct sensor_override o = {
        .accel_active = true, .a_rms_m_s2 = 1.5f, .temp_active = true, .temp_centi_c = 3150
    };

    sensor_set_override(&o);
    zassert_ok(sensor_sampling_begin(K_NO_WAIT), "sampling did not begin");
    err = sensor_sampling_end_wait(&rms);
    zassert_equal(err, 0, "motion with a 1.5 m/s^2 override returned %d, want 0", err);
    zassert_within(rms, 1.5f, 1e-6f, "motion %f, want the override 1.5", (double)rms);
    err = sensor_get_temp(&t);
    zassert_equal(err, 0, "temp with a 3150 override returned %d, want 0", err);
    zassert_equal(t, 3150, "temp %d, want the override 3150", t);

    o.accel_fault = true;
    o.temp_fault = true;
    sensor_set_override(&o);
    rms = -1.0f;
    t = 0;
    zassert_ok(sensor_sampling_begin(K_NO_WAIT), "sampling did not begin");
    err = sensor_sampling_end_wait(&rms);
    zassert_equal(err, -EIO, "motion with a fault override returned %d, want -EIO", err);
    zassert_within(rms, -1.0f, 0.0f, "motion fault wrote %f, want the output untouched",
                   (double)rms);
    err = sensor_get_temp(&t);
    zassert_equal(err, -EIO, "temp with a fault override returned %d, want -EIO", err);
    zassert_equal(t, INT16_MIN, "temp fault wrote %d, want INT16_MIN", t);
}

ZTEST(sensor_io, test_override_is_copied)
{
    float rms = 0.0f;
    struct sensor_override o = { .accel_active = true, .a_rms_m_s2 = 2.0f };

    sensor_set_override(&o);
    o.a_rms_m_s2 = 9.0f;
    zassert_ok(sensor_sampling_begin(K_NO_WAIT), "sampling did not begin");
    zassert_equal(sensor_sampling_end_wait(&rms), 0, "motion with a 2.0 m/s^2 override failed");
    zassert_within(rms, 2.0f, 1e-6f, "motion %f after the caller changed its copy, want 2.0",
                   (double)rms);
}

ZTEST(sensor_io, test_clear_restores_device)
{
    float rms = -1.0f;
    int16_t t = 0;
    int err;
    struct sensor_override o = { .accel_active = true, .temp_active = true };

    sensor_set_override(&o);
    sensor_set_override(NULL);
    zassert_ok(sensor_sampling_begin(K_NO_WAIT), "sampling did not begin");
    err = sensor_sampling_end_wait(&rms);
    zassert_equal(err, -ENODEV, "motion with no device returned %d, want -ENODEV", err);
    zassert_within(rms, -1.0f, 0.0f, "motion with no device wrote %f, want the output untouched",
                   (double)rms);
    err = sensor_get_temp(&t);
    zassert_equal(err, -ENODEV, "temp with no device returned %d, want -ENODEV", err);
    zassert_equal(t, INT16_MIN, "temp with no device wrote %d, want INT16_MIN", t);
}
