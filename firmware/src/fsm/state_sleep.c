#include "ble/ble_service.h"
#include "fsm/state_sleep.h"
#include "fsm/uplink.h"
#include "pipeline/pipeline.h"
#include "ui/led.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

#define SLEEP_BEAT_MS 4000

void state_sleep_run(state_top_e from)
{
    __ASSERT(from == STATE_IDLE, "SLEEP entered from %d", from);
    ARG_UNUSED(from);

    pipeline_stop();
    ble_adv_stop();
    (void)ble_disconnect();
    uplink_link_lost();
    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_BEAT, SLEEP_BEAT_MS, 0);
}
