#include "ble/ble_service.h"
#include "fsm/state_machine.h"
#include "fsm/state_shutdown.h"
#include "fsm/uplink.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

#define SHUTDOWN_PRESS_FLASH_MS 2000

static bool needs_press;

void state_shutdown_run(state_top_e from)
{
    __ASSERT(from == STATE_BOOT
                 || from == STATE_FAULT
                 || from == STATE_IDLE
                 || from == STATE_MEASURING
                 || from == STATE_PROCESSING
                 || from == STATE_ERROR
                 || from == STATE_PAIRING
                 || from == STATE_SLEEP,
             "SHUTDOWN entered from %d", from);

    needs_press = from == STATE_FAULT;
    pipeline_stop();
    ble_adv_stop();
    (void)ble_disconnect();
    uplink_link_lost();
}

bool state_shutdown_process_event(state_event_e *event)
{
    const bool battery_ok = battery_level() != BATTERY_LEVEL_CRITICAL;

    if (*event == STATE_EVENT_BATTERY_CHANGED) {
        if (needs_press || !battery_ok) {
            return true;
        }
        *event = STATE_EVENT_BATTERY_MARGIN_OK;
        return false;
    }
    if (*event == STATE_EVENT_BUTTON_SHORT && !(needs_press && battery_ok)) {
        led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_FAST, 0, SHUTDOWN_PRESS_FLASH_MS);
        return true;
    }
    return false;
}
