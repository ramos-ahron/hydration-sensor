#include "sensors/sensor.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>

#include <zephyr/ztest.h>
ZTEST_SUITE(sensor_a_rms, NULL, NULL, NULL, NULL, NULL);

static void before(void *f)
{
    ARG_UNUSED(f);
    sensor_set_override(NULL);
}
ZTEST_SUITE(sensor_io, NULL, NULL, before, NULL, NULL);

ZTEST(sensor_a_rms, test_constant_is_zero)
{
    const float a[4][3] = { { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 } };

    zassert_within(sensor_a_rms(a, 4), 0.0f, 1e-6f, "4 equal samples: a_rms %f, want 0",
                   (double)sensor_a_rms(a, 4));
}

ZTEST(sensor_a_rms, test_empty_is_nan)
{
    const float a[1][3] = { { 0 } };

    zassert_true(isnan(sensor_a_rms(a, 0)), "0 samples: a_rms %f, want NaN",
                 (double)sensor_a_rms(a, 0));
}

ZTEST(sensor_a_rms, test_alternating)
{
    const float a[4][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { -1, 0, 0 } };

    zassert_within(sensor_a_rms(a, 4), 1.0f, 1e-6f, "x = +1, -1, +1, -1: a_rms %f, want 1",
                   (double)sensor_a_rms(a, 4));
}

ZTEST(sensor_a_rms, test_gravity_offset_cancels)
{
    const float a[4][3] = { { 1, 0, 9.81f }, { -1, 0, 9.81f }, { 1, 0, 9.81f }, { -1, 0, 9.81f } };

    zassert_within(sensor_a_rms(a, 4), 1.0f, 1e-4f, "x = +-1 on 9.81 z: a_rms %f, want 1",
                   (double)sensor_a_rms(a, 4));
}

ZTEST(sensor_a_rms, test_three_axis)
{
    const float a[2][3] = { { 1, 1, 1 }, { 3, 5, 7 } };

    zassert_within(sensor_a_rms(a, 2), sqrtf(14.0f), 1e-5f,
                   "(1, 1, 1) and (3, 5, 7): a_rms %f, want sqrt(14)", (double)sensor_a_rms(a, 2));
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
    err = sensor_get_motion(&rms);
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
    err = sensor_get_motion(&rms);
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
    zassert_equal(sensor_get_motion(&rms), 0, "motion with a 2.0 m/s^2 override failed");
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
    err = sensor_get_motion(&rms);
    zassert_equal(err, -ENODEV, "motion with no device returned %d, want -ENODEV", err);
    zassert_within(rms, -1.0f, 0.0f, "motion with no device wrote %f, want the output untouched",
                   (double)rms);
    err = sensor_get_temp(&t);
    zassert_equal(err, -ENODEV, "temp with no device returned %d, want -ENODEV", err);
    zassert_equal(t, INT16_MIN, "temp with no device wrote %d, want INT16_MIN", t);
}
