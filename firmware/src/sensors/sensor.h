#ifndef SENSOR_H
#define SENSOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Number of accelerometer axes in one sample: x, y and z. */
#define SENSOR_AXES 3

/**
 * @brief Calculates a_rms for a window of 3-axis samples.
 *
 * a_rms is the square root of the mean squared distance between each sample and the mean
 * sample. The function has no side effects.
 *
 * @param[in] a  Samples. Each row is one x, y, z sample.
 * @param[in] n  Number of rows in @p a.
 *
 * @return a_rms in the units of @p a.
 * @retval NAN  @p n is 0.
 */
float sensor_a_rms(const float (*a)[SENSOR_AXES], size_t n);

/**
 * @brief Checks that the accelerometer and the temperature sensor are ready.
 *
 * The function logs the state of each device. A missing device is not an error here.
 * sensor_get_motion() and sensor_get_temp() report it when they read.
 *
 * @retval 0  Always.
 */
int sensor_init(void);

/**
 * @brief Measures motion as a_rms in m/s^2.
 *
 * The function reads ACCEL_WINDOW_SAMPLES samples, ACCEL_SAMPLE_PERIOD_MS apart, and
 * calculates sensor_a_rms(). It blocks for the full window. If the accelerometer test override
 * is active (CONFIG_SENSOR_TEST_OVERRIDE only), the function uses the override and does not block.
 *
 * @param[out] rms  Receives a_rms in m/s^2. Does not change on failure.
 *
 * @retval 0        Success.
 * @retval -ENODEV  The accelerometer is missing or not ready.
 * @retval -EIO     A read failed, all samples are identical (stuck sensor), or the test
 *                  override sets a fault.
 */
int sensor_get_motion(float *rms_m_s2);

/**
 * @brief Reads the fixture temperature from the temperature sensor.
 *
 * The function rounds the reading to the nearest 0.01 C. If the temperature test override is
 * active (CONFIG_SENSOR_TEST_OVERRIDE only), the function uses the override and does not read the
 * sensor.
 *
 * @param[out] centi_c  Receives the temperature in 0.01 C. Set to INT16_MIN on failure.
 *
 * @retval 0        Success.
 * @retval -ENODEV  The temperature sensor is missing or not ready.
 * @retval -EIO     A read failed, the value is out of the int16_t range, or the test override
 *                  sets a fault.
 */
int sensor_get_temp(int16_t *centi_c);

#ifdef CONFIG_SENSOR_TEST_OVERRIDE
/**
 * @brief Test overrides. This is a test hook.
 *
 * The hook exists only in test builds that turn on CONFIG_SENSOR_TEST_OVERRIDE
 * (firmware/tests/Kconfig.faults).
 */
struct sensor_override {
    bool accel_active;    /**< If true, sensor_get_motion() uses the two fields below. */
    bool accel_fault;     /**< If true, sensor_get_motion() returns -EIO. */
    float a_rms_m_s2;     /**< Value that sensor_get_motion() returns, in m/s^2. */
    bool temp_active;     /**< If true, sensor_get_temp() uses the two fields below. */
    bool temp_fault;      /**< If true, sensor_get_temp() returns -EIO. */
    int16_t temp_centi_c; /**< Value that sensor_get_temp() returns, in 0.01 C. */
};

/**
 * @brief Sets or clears the test overrides. This is a test hook.
 *
 * @param[in] ovr  Overrides to copy. NULL clears every override.
 */
void sensor_set_override(const struct sensor_override *ovr);
#endif  // CONFIG_SENSOR_TEST_OVERRIDE

#endif  // SENSOR_H
