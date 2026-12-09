#include "crash/crash.h"
#include "fsm/state_boot.h"
#include "fsm/state_fault.h"
#include "ui/led.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

void state_fault_run(state_top_e from)
{
    __ASSERT(from == STATE_BOOT, "FAULT entered from %d", from);
    ARG_UNUSED(from);

    crash_init_step_e step;
    int err;

    led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_FAST, 0, 0);
    state_boot_failure(&step, &err);
    (void)crash_failure_record(CRASH_KIND_INIT_FAIL, step, err);
}
