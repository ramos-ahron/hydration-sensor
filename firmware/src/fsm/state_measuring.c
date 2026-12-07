#include "fsm/state_measuring.h"
#include "pipeline/pipeline.h"
#include "ui/led.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

void state_measuring_run(state_top_e from)
{
    __ASSERT(from == STATE_IDLE, "MEASURING entered from %d", from);
    ARG_UNUSED(from);

    led_request(LED_PRIO_MEASURE, LED_MAGENTA, LED_PAT_SLOW, 0, 0);
    pipeline_measure();
}
