#include "ble/ble_service.h"
#include "fsm/state_boot.h"
#include "fsm/state_machine.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"
#include "storage/record.h"
#include "ui/led.h"

#include <errno.h>

#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

#define BOOT_DWELL_MS 500

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

void state_boot_run(state_top_e from)
{
    __ASSERT(
        from == STATE_BOOT || from == STATE_FAULT || from == STATE_SLEEP || from == STATE_SHUTDOWN,
        "BOOT entered from %d", from);

    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_STEADY, 0, 0);
    if (from == STATE_BOOT && safety_reset_was_watchdog()) {
        LOG_WRN("BOOT after watchdog reset");
    }

    int afe_err = afe_init();

    if (afe_err == 0) {
        (void)afe_stop();
    } else if (afe_err == -ENOTSUP) {
        LOG_WRN("AFE not implemented");
        afe_err = 0;
    }

    int err = safety_init();
    err = err ? err : record_init();
    err = err ? err : ble_init();
    err = err ? err : sensor_init();
    err = err ? err : afe_err;

    if (err) {
        LOG_ERR("init failed (err %d)", err);
    }
    fsm_timer_start(FSM_TIMER_BOOT, err ? STATE_EVENT_INIT_FAIL : STATE_EVENT_INIT_OK,
                    BOOT_DWELL_MS);
}
