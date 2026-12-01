#ifndef PIPELINE_H
#define PIPELINE_H

#include <stdint.h>

typedef enum {
    PIPELINE_REJECT_NONE,
    PIPELINE_REJECT_CHARGING,
    PIPELINE_REJECT_AFE,
    PIPELINE_REJECT_MATH,
} pipeline_reject_e;

struct pipeline_result {
    pipeline_reject_e reject;
    int16_t temp_centi_c; /**< sensor_get_temp() in 0.01 C. INT16_MIN if not available. */
    int16_t a_rms_mm_s2;  /**< sensor_get_motion() result in mm/s^2. INT16_MIN if not available. */
    int16_t battery_mv;   /**< battery_mv() in mV. INT16_MIN if not available. */
};

/**
 * @brief Starts the measurement step on the pipeline work queue.
 *
 * The function returns at once. The step clears the result, checks safety and runs afe_measure().
 * Then it posts one event:
 * - ACQUIRED_SAMPLES: the sweep is done, or safety_check() failed. For a safety failure, the
 *   result holds PIPELINE_REJECT_CHARGING and pipeline_process() does not run the math.
 * - SENSOR_FAULT: afe_measure() failed, or the drive was refused because the watchdog is
 *   unavailable (safety_drive_begin() failed). The result holds PIPELINE_REJECT_AFE.
 *
 * A stub that returns -ENOTSUP is "not implemented". The step logs a warning and continues.
 */
void pipeline_measure(void);

/**
 * @brief Starts the processing step on the pipeline work queue.
 *
 * The function returns at once. The step runs the BioZ math in order and stops at the first
 * failure. A failure sets PIPELINE_REJECT_MATH in the result. -ENOTSUP is not a failure. The step
 * always posts COMPUTE_DONE.
 */
void pipeline_process(void);

/**
 * @brief Gets the result of the last measurement.
 *
 * @return The result. It is valid after COMPUTE_DONE, until the next pipeline_measure().
 */
const struct pipeline_result *pipeline_result(void);

/**
 * @brief Cancels a pending step, waits for a running step to end and stops the drive.
 *
 * The drive is off when the function returns, and the FSM thread may use the AFE. A step that
 * ended may still have posted its event. The function blocks, so call it only from the FSM
 * thread.
 */
void pipeline_stop(void);

#endif  // PIPELINE_H
