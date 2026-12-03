#ifndef SENSOR_H
#define SENSOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SENSOR_AXES 3

float sensor_a_rms(const float (*a)[SENSOR_AXES], size_t n);

int sensor_init(void);

int sensor_get_motion(float *rms_m_s2);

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
