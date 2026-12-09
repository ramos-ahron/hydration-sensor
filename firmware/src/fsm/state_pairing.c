#include "ble/ble_service.h"
#include "fsm/state_machine.h"
#include "fsm/state_pairing.h"
#include "ui/led.h"
#include "uplink/uplink.h"

#include <stdbool.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

static bool dropping_link;

void state_pairing_run(state_top_e from)
{
    __ASSERT(from == STATE_IDLE, "PAIRING entered from %d", from);
    ARG_UNUSED(from);

    dropping_link = ble_disconnect() == 0;
    uplink_link_lost();
    ble_adv_pairing();
    led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW, 0, 0);
    fsm_timer_start(FSM_TIMER_PAIRING, STATE_EVENT_PAIRING_TIMEOUT,
                    CONFIG_PAIRING_TIMEOUT_S * MSEC_PER_SEC);
}

bool state_pairing_process_event(state_event_e *event)
{
    if (!dropping_link) {
        return false;
    }
    if (*event == STATE_EVENT_LINK_LOST) {
        dropping_link = false;
        return true;
    }
    return *event == STATE_EVENT_CONNECTION_COMPLETE;
}
