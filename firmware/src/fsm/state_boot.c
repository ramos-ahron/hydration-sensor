#include "ble/ble_service.h"
#include "common/enum_to_string.h"
#include "crash/crash.h"
#include "fsm/state_boot.h"
#include "fsm/state_machine.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"
#include "storage/record.h"
#include "ui/led.h"

#include <errno.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

#define BOOT_DWELL_MS 500

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

static crash_init_step_e failed_step;
static int failed_err;

void state_boot_run(state_top_e from)
{
    __ASSERT(
        from == STATE_BOOT || from == STATE_FAULT || from == STATE_SLEEP || from == STATE_SHUTDOWN,
        "BOOT entered from %d", from);

    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_STEADY, 0, 0);
    if (from == STATE_BOOT && (safety_reset_cause() & RESET_WATCHDOG) != 0) {
        LOG_WRN("BOOT after watchdog reset");
    }

    int afe_err = afe_init();

    if (afe_err == 0) {
        (void)afe_stop();
    } else if (afe_err == -ENOTSUP) {
        LOG_WRN("AFE not implemented");
        afe_err = 0;
    }

    crash_init_step_e step = CRASH_INIT_STEP_SAFETY;
    int err = safety_init();

    (void)crash_init(from == STATE_BOOT ? safety_reset_cause() : 0);
    if (err == 0) {
        step = CRASH_INIT_STEP_RECORD;
        err = record_init();
    }
    if (err == 0) {
        step = CRASH_INIT_STEP_BLE;
        err = ble_init();
    }
    if (err == 0) {
        step = CRASH_INIT_STEP_SENSOR;
        err = sensor_init();
    }
    if (err == 0) {
        step = CRASH_INIT_STEP_AFE;
        err = afe_err;
    }

    failed_step = err != 0 ? step : CRASH_INIT_STEP_NONE;
    failed_err = err;
    if (err) {
        LOG_ERR("init failed at %s (err %d)", crash_init_step_to_string(step), err);
    }
    fsm_timer_start(FSM_TIMER_BOOT, err ? STATE_EVENT_INIT_FAIL : STATE_EVENT_INIT_OK,
                    BOOT_DWELL_MS);
}

void state_boot_failure(crash_init_step_e *step, int *err)
{
    *step = failed_step;
    *err = failed_err;
}
