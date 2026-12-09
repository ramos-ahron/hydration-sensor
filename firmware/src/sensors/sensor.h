#ifndef SENSOR_H
#define SENSOR_H

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys_clock.h>

#define SENSOR_AXES            3
#define SENSOR_THREAD_PRIORITY 4

struct sensor_motion {
    uint32_t samples;
    bool moved;
    float first[SENSOR_AXES];
    float mean[SENSOR_AXES];
    float sum_sq_dev;
};

void sensor_motion_reset(struct sensor_motion *m);

void sensor_motion_add(struct sensor_motion *m, const float a[SENSOR_AXES]);

float sensor_motion_rms(const struct sensor_motion *m);

bool sensor_motion_stuck(const struct sensor_motion *m);

bool sensor_sampling_done(uint32_t samples, bool stop_requested);

int sensor_temp_centi_c(int32_t val1, int32_t val2_micro, int16_t *centi_c);

int sensor_init(void);

int sensor_sampling_begin(k_timeout_t timeout);

int sensor_sampling_end_wait(float *rms_m_s2);

int sensor_get_temp(int16_t *centi_c);

#ifdef CONFIG_SENSOR_TEST_OVERRIDE
struct sensor_override {
    bool accel_active;
    bool accel_fault;
    float a_rms_m_s2;
    bool temp_active;
    bool temp_fault;
    int16_t temp_centi_c;
};

void sensor_set_override(const struct sensor_override *ovr);
#endif

#endif
