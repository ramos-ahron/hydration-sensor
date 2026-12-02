#include "bioz/bioz.h"
#include "fsm/state_machine.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"

#include <errno.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

// PIPELINE_PRIORITY is lower than the priority of the FSM thread, so the FSM stays responsive
// during a step.
#define PIPELINE_STACK_SIZE 2048
#define PIPELINE_PRIORITY   5

LOG_MODULE_REGISTER(pipeline, LOG_LEVEL_INF);

static struct pipeline_result result;

/*
 * The steps block their queue while they run: sensor_get_motion() waits for a full motion window.
 * They get their own queue, so the FSM timers and the BLE retry on the system work queue still run
 * during a step.
 */
static K_THREAD_STACK_DEFINE(pipeline_stack, PIPELINE_STACK_SIZE);
static struct k_work_q pipeline_q;

/**
 * @brief Checks the return value of a stub.
 *
 * @param[in] err   Return value.
 * @param[in] name  Function name for the log.
 *
 * @return true when @p err is a failure. -ENOTSUP is not a failure.
 */
static bool failed(int err, const char *name)
{
    if (err == -ENOTSUP) {
        LOG_WRN("%s not implemented", name);
        return false;
    }
    if (err != 0) {
        LOG_ERR("%s failed (err %d)", name, err);
    }
    return err != 0;
}

/**
 * @brief Work handler that acquires the samples.
 *
 * The function clears the result. If safety_check() fails, it sets PIPELINE_REJECT_CHARGING and
 * posts ACQUIRED_SAMPLES. If safety_drive_begin() fails, the function does not turn on the drive:
 * it logs that the watchdog is unavailable, sets PIPELINE_REJECT_AFE, and posts SENSOR_FAULT.
 * Otherwise it runs afe_measure() with the drive on. A failed measurement stops the AFE, sets
 * PIPELINE_REJECT_AFE, and posts SENSOR_FAULT. A good measurement reads the temperature, the motion
 * and the battery voltage into the result, then posts ACQUIRED_SAMPLES.
 *
 * @param[in] work  Work item that ran. The function does not use this value.
 */
static void measure_handler(struct k_work *work)
{
    ARG_UNUSED(work);

    // A reject is stored too. INT16_MIN marks each value that the step did not read.
    result = (struct pipeline_result){ .temp_centi_c = INT16_MIN,
                                       .a_rms_mm_s2 = INT16_MIN,
                                       .battery_mv = INT16_MIN };

    if (safety_check() != 0) {
        result.reject = PIPELINE_REJECT_CHARGING;
        fsm_post(STATE_EVENT_ACQUIRED_SAMPLES);
        return;
    }

    const int wdt_err = safety_drive_begin();

    if (wdt_err != 0) {
        // The drive never ran. PIPELINE_REJECT_AFE keeps the wire format (ADR 0001).
        LOG_ERR("drive refused: watchdog unavailable (err %d)", wdt_err);
        result.reject = PIPELINE_REJECT_AFE;
        fsm_post(STATE_EVENT_SENSOR_FAULT);
        return;
    }

    const int err = afe_measure();
    safety_drive_end();

    if (failed(err, "afe_measure")) {
        (void)afe_stop();
        result.reject = PIPELINE_REJECT_AFE;
        fsm_post(STATE_EVENT_SENSOR_FAULT);
        return;
    }

    // sensor_get_temp() sets INT16_MIN on failure. sensor_get_motion() blocks for the motion
    // window.
    float rms_m_s2;
    const int mv = battery_mv();

    (void)sensor_get_temp(&result.temp_centi_c);
    result.a_rms_mm_s2 = sensor_get_motion(&rms_m_s2) == 0
                             ? (int16_t)MIN(rms_m_s2 * 1000.0f + 0.5f, INT16_MAX)
                             : INT16_MIN;
    result.battery_mv = mv < 0 ? INT16_MIN : (int16_t)MIN(mv, INT16_MAX);
    fsm_post(STATE_EVENT_ACQUIRED_SAMPLES);
}

/**
 * @brief Work handler that computes the result.
 *
 * The function runs bioz_calibrate(), bioz_fit(), bioz_quality() and bioz_score() in this order.
 * It stops at the first step that fails and sets PIPELINE_REJECT_MATH. The function always posts
 * COMPUTE_DONE.
 *
 * @param[in] work  Work item that ran. The function does not use this value.
 */
static void process_handler(struct k_work *work)
{
    ARG_UNUSED(work);
    static const struct {
        const char *name;
        int (*fn)(void);
    } steps[] = {
        { "bioz_calibrate", bioz_calibrate },
        { "bioz_fit", bioz_fit },
        { "bioz_quality", bioz_quality },
        { "bioz_score", bioz_score },
    };

    for (size_t i = 0; i < ARRAY_SIZE(steps) && result.reject == PIPELINE_REJECT_NONE; i++) {
        if (failed(steps[i].fn(), steps[i].name)) {
            result.reject = PIPELINE_REJECT_MATH;
        }
    }
    fsm_post(STATE_EVENT_COMPUTE_DONE);
}

static K_WORK_DEFINE(measure_work, measure_handler);
static K_WORK_DEFINE(process_work, process_handler);

/**
 * @brief Starts the pipeline work queue.
 *
 * Zephyr calls this function at boot through SYS_INIT.
 *
 * @retval 0  Always.
 */
static int pipeline_init(void)
{
    static const struct k_work_queue_config cfg = { .name = "pipeline" };

    k_work_queue_init(&pipeline_q);
    k_work_queue_start(&pipeline_q, pipeline_stack, K_THREAD_STACK_SIZEOF(pipeline_stack),
                       PIPELINE_PRIORITY, &cfg);
    return 0;
}
SYS_INIT(pipeline_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

void pipeline_measure(void)
{
    (void)k_work_submit_to_queue(&pipeline_q, &measure_work);
}

void pipeline_process(void)
{
    (void)k_work_submit_to_queue(&pipeline_q, &process_work);
}

const struct pipeline_result *pipeline_result(void)
{
    return &result;
}

void pipeline_stop(void)
{
    struct k_work_sync sync;

    (void)k_work_cancel_sync(&measure_work, &sync);
    (void)k_work_cancel_sync(&process_work, &sync);
    (void)afe_stop();
}
