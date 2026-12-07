#include "ble/ble_service.h"
#include "fsm/state_machine.h"
#include "fsm/state_shutdown.h"
#include "fsm/uplink.h"
#include "pipeline/pipeline.h"

#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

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
    ARG_UNUSED(from);

    pipeline_stop();
    ble_adv_stop();
    (void)ble_disconnect();
    uplink_link_lost();
}
