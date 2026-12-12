#include "fsm/state_machine.h"
#include "fsm/state_sleep.h"
#include "ui/led.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

#define SLEEP_BEAT_MS 4000

void state_sleep_run(state_top_e from)
{
    __ASSERT(from == STATE_IDLE, "SLEEP entered from %d", from);
    ARG_UNUSED(from);

    fsm_stop_activity();
    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_BEAT, SLEEP_BEAT_MS, 0);
}
