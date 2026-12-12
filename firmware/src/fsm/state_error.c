#include "crash/crash.h"
#include "fsm/state_error.h"
#include "fsm/state_machine.h"
#include "fsm/state_processing.h"
#include "ui/led.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

void state_error_run(state_top_e from, state_event_e event)
{
    __ASSERT((from == STATE_MEASURING && event == STATE_EVENT_SENSOR_FAULT)
                 || (from == STATE_PROCESSING && event == STATE_EVENT_WRITE_ERROR),
             "ERROR entered from %d on %d", from, event);
    ARG_UNUSED(from);

    if (event == STATE_EVENT_WRITE_ERROR) {
        led_request(LED_PRIO_STORAGE, LED_YELLOW, LED_PAT_SLOW, 0, 0);
        (void)crash_failure_record(CRASH_KIND_WRITE_ERROR, CRASH_INIT_STEP_NONE, 0);
        return;
    }

    (void)crash_failure_record(CRASH_KIND_SENSOR_FAULT, CRASH_INIT_STEP_NONE, 0);
    led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_SLOW, 0, 0);
    if (state_processing_store_result() != 0) {
        LOG_ERR("Device-fault reject not stored");
        return;
    }
    fsm_post(STATE_EVENT_TX_KICK);
}
