#include "hs/thresholds.h"
#include "sensors/sensor.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/atomic.h>

#define SENSOR_STACK_SIZE 1024

LOG_MODULE_REGISTER(sensor, LOG_LEVEL_INF);

BUILD_ASSERT(ACCEL_MAX_SAMPLES >= ACCEL_WINDOW_SAMPLES,
             "the sampling bound must allow the minimum motion window");

static const struct device *const accel_dev = DEVICE_DT_GET_OR_NULL(DT_ALIAS(accel0));
static const struct device *const temp_dev = DEVICE_DT_GET_OR_NULL(DT_ALIAS(temp0));

#ifdef CONFIG_SENSOR_TEST_OVERRIDE
static struct sensor_override ovr;
#endif
static atomic_t sampling_stop;
static bool sampling_open;
static bool sampling_overridden;
static int sampled_err;
static float sampled_rms_m_s2;
static K_MUTEX_DEFINE(sampling_lock);
static K_SEM_DEFINE(sampling_start, 0, 1);
static K_SEM_DEFINE(sampling_done, 0, 1);

static bool dev_usable(const struct device *dev)
{
    return dev != NULL && device_is_ready(dev);
}

#ifdef CONFIG_SENSOR_TEST_OVERRIDE
static bool accel_overridden(void)
{
    return ovr.accel_active;
}

static int accel_override(float *rms_m_s2)
{
    if (ovr.accel_fault) {
        return -EIO;
    }
    *rms_m_s2 = ovr.a_rms_m_s2;
    return 0;
}
#else
static bool accel_overridden(void)
{
    return false;
}

static int accel_override(float *rms_m_s2)
{
    ARG_UNUSED(rms_m_s2);
    return -ENODEV;
}
#endif

static int sample_until_stopped(float *rms_m_s2)
{
    struct sensor_motion m;

    sensor_motion_reset(&m);
    if (!dev_usable(accel_dev)) {
        return -ENODEV;
    }
    while (!sensor_sampling_done(m.samples, atomic_get(&sampling_stop) != 0)) {
        struct sensor_value v[SENSOR_AXES];
        float a[SENSOR_AXES];

        if (m.samples > 0) {
            k_msleep(ACCEL_SAMPLE_PERIOD_MS);
        }
        if (sensor_sample_fetch(accel_dev) != 0
            || sensor_channel_get(accel_dev, SENSOR_CHAN_ACCEL_XYZ, v) != 0) {
            return -EIO;
        }
        for (int k = 0; k < SENSOR_AXES; k++) {
            a[k] = sensor_value_to_float(&v[k]);
        }
        sensor_motion_add(&m, a);
    }
    if (sensor_motion_stuck(&m)) {
        return -EIO;
    }
    *rms_m_s2 = sensor_motion_rms(&m);
    return 0;
}

static void sampler_fn(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    for (;;) {
        (void)k_sem_take(&sampling_start, K_FOREVER);
        sampled_err = sample_until_stopped(&sampled_rms_m_s2);
        k_sem_give(&sampling_done);
    }
}
K_THREAD_DEFINE(sensor_sampler, SENSOR_STACK_SIZE, sampler_fn, NULL, NULL, NULL,
                SENSOR_THREAD_PRIORITY, 0, 0);

void sensor_motion_reset(struct sensor_motion *m)
{
    *m = (struct sensor_motion){ 0 };
}

void sensor_motion_add(struct sensor_motion *m, const float a[SENSOR_AXES])
{
    m->samples++;
    if (m->samples == 1) {
        memcpy(m->first, a, sizeof(m->first));
    } else if (memcmp(a, m->first, sizeof(m->first)) != 0) {
        m->moved = true;
    }
    for (int k = 0; k < SENSOR_AXES; k++) {
        const float d = a[k] - m->mean[k];

        m->mean[k] += d / (float)m->samples;
        m->sum_sq_dev += d * (a[k] - m->mean[k]);
    }
}

float sensor_motion_rms(const struct sensor_motion *m)
{
    if (m->samples == 0) {
        return NAN;
    }
    return sqrtf(m->sum_sq_dev / (float)m->samples);
}

bool sensor_motion_stuck(const struct sensor_motion *m)
{
    return m->samples > 0 && !m->moved;
}

bool sensor_sampling_done(uint32_t samples, bool stop_requested)
{
    return samples >= ACCEL_MAX_SAMPLES || (samples >= ACCEL_WINDOW_SAMPLES && stop_requested);
}

int sensor_temp_centi_c(int32_t val1, int32_t val2_micro, int16_t *centi_c)
{
    const int64_t cc =
        (int64_t)val1 * 100 + ((int64_t)val2_micro + (val2_micro >= 0 ? 5000 : -5000)) / 10000;

    if (cc <= INT16_MIN || cc > INT16_MAX) {
        return -EIO;
    }
    *centi_c = (int16_t)cc;
    return 0;
}

int sensor_init(void)
{
    LOG_INF("accel0 %s, temp0 %s", dev_usable(accel_dev) ? "ready" : "missing",
            dev_usable(temp_dev) ? "ready" : "missing");
    return 0;
}

int sensor_sampling_begin(k_timeout_t timeout)
{
    const int err = k_mutex_lock(&sampling_lock, timeout);

    if (err != 0) {
        return err;
    }
    sampling_open = true;
    sampling_overridden = accel_overridden();
    if (!sampling_overridden) {
        atomic_clear(&sampling_stop);
        k_sem_give(&sampling_start);
    }
    return 0;
}

int sensor_sampling_end_wait(float *rms_m_s2)
{
    float rms = 0.0f;
    int err;

    __ASSERT(sampling_open, "sampling ended without a begin");

    if (sampling_overridden) {
        err = accel_override(&rms);
    } else {
        atomic_set(&sampling_stop, 1);
        (void)k_sem_take(&sampling_done, K_FOREVER);
        err = sampled_err;
        rms = sampled_rms_m_s2;
    }
    sampling_open = false;
    (void)k_mutex_unlock(&sampling_lock);
    if (err == 0) {
        *rms_m_s2 = rms;
    }
    return err;
}

int sensor_get_temp(int16_t *centi_c)
{
    *centi_c = INT16_MIN;
#ifdef CONFIG_SENSOR_TEST_OVERRIDE
    if (ovr.temp_active) {
        if (ovr.temp_fault) {
            return -EIO;
        }
        *centi_c = ovr.temp_centi_c;
        return 0;
    }
#endif
    if (!dev_usable(temp_dev)) {
        return -ENODEV;
    }
    struct sensor_value v;
    if (sensor_sample_fetch(temp_dev) != 0
        || sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &v) != 0) {
        return -EIO;
    }
    return sensor_temp_centi_c(v.val1, v.val2, centi_c);
}

#ifdef CONFIG_SENSOR_TEST_OVERRIDE
void sensor_set_override(const struct sensor_override *o)
{
    if (o == NULL) {
        memset(&ovr, 0, sizeof(ovr));
    } else {
        ovr = *o;
    }
}
#endif

#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>

static int cmd_ctx(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);
    float rms_m_s2 = 0.0f;
    int16_t centi_c;
    int rm;
    int rt;

    rm = sensor_sampling_begin(K_NO_WAIT);
    if (rm == 0) {
        rm = sensor_sampling_end_wait(&rms_m_s2);
    }
    rt = sensor_get_temp(&centi_c);

    shell_print(sh, "motion rc=%d a_rms=%d mm/s^2", rm, rm == 0 ? (int)(rms_m_s2 * 1000.0f) : 0);
    shell_print(sh, "temp rc=%d centi_c=%d", rt, (int)centi_c);
    return 0;
}

SHELL_SUBCMD_ADD((hs), ctx, NULL, "Read context sensors", cmd_ctx, 1, 0);
#endif
