#include "ble/ble_service.h"
#include "fsm/state_machine.h"
#include "fsm/state_shutdown.h"
#include "pipeline/pipeline.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

void state_shutdown_run(state_top_e from)
{
    __ASSERT(from == STATE_INIT
                 || from == STATE_INIT_FAULT
                 || from == STATE_ACTIVE
                 || from == STATE_SLEEP,
             "SHUTDOWN entered from %d", from);
    ARG_UNUSED(from);

    // A battery event can leave ACTIVE during a sweep. Turn the drive off first.
    pipeline_stop();
    ble_adv_stop();
    ble_disconnect();
}
