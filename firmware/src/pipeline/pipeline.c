#include "bioz/bioz.h"
#include "fsm/state_machine.h"
#include "hs/thresholds.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"

#include <errno.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#define PIPELINE_STACK_SIZE 2048
#define PIPELINE_PRIORITY   5

LOG_MODULE_REGISTER(pipeline, LOG_LEVEL_INF);

BUILD_ASSERT(SENSOR_THREAD_PRIORITY < PIPELINE_PRIORITY,
             "motion sampling must preempt the sweep to keep its sample period");

static struct pipeline_result result;

static K_THREAD_STACK_DEFINE(pipeline_stack, PIPELINE_STACK_SIZE);
static struct k_work_q pipeline_q;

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

static void measure_handler(struct k_work *work)
{
    ARG_UNUSED(work);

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
        LOG_ERR("drive refused: watchdog unavailable (err %d)", wdt_err);
        result.reject = PIPELINE_REJECT_AFE;
        fsm_post(STATE_EVENT_SENSOR_FAULT);
        return;
    }

    (void)sensor_sampling_begin(K_FOREVER);
    const int err = afe_measure();
    safety_drive_end();
    float rms_m_s2 = 0.0f;
    const int motion_err = sensor_sampling_end_wait(&rms_m_s2);

    if (failed(err, "afe_measure")) {
        (void)afe_stop();
        result.reject = PIPELINE_REJECT_AFE;
        fsm_post(STATE_EVENT_SENSOR_FAULT);
        return;
    }

    const int mv = battery_mv();

    (void)sensor_get_temp(&result.temp_centi_c);
    result.a_rms_mm_s2 =
        motion_err == 0 ? (int16_t)MIN(rms_m_s2 * 1000.0f + 0.5f, INT16_MAX) : INT16_MIN;
    result.battery_mv = mv < 0 ? INT16_MIN : (int16_t)MIN(mv, INT16_MAX);
    if (motion_err == 0 && result.a_rms_mm_s2 > MOTION_REJECT_MM_S2) {
        result.reject = PIPELINE_REJECT_MOTION;
    }
    fsm_post(STATE_EVENT_ACQUIRED_SAMPLES);
}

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
