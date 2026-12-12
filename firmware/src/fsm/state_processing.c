#include "ble/packet.h"
#include "fsm/state_machine.h"
#include "fsm/state_processing.h"
#include "pipeline/pipeline.h"
#include "storage/record.h"
#include "ui/led.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/util.h>

void state_processing_run(state_top_e from)
{
    __ASSERT(from == STATE_MEASURING, "PROCESSING entered from %d", from);
    ARG_UNUSED(from);

    led_request(LED_PRIO_MEASURE, LED_MAGENTA, LED_PAT_FAST, 0, 0);
    pipeline_process();
}

bool state_processing_process_event(state_event_e *event)
{
    if (*event != STATE_EVENT_COMPUTE_DONE) {
        return false;
    }

    const int err = state_processing_store_result();

    if (err == 0) {
        fsm_post(STATE_EVENT_TX_KICK);
    }
    *event = err == 0 ? STATE_EVENT_STORE_DONE : STATE_EVENT_WRITE_ERROR;
    return false;
}

int state_processing_store_result(void)
{
    struct packet pkt;
    uint8_t buf[PACKET_SIZE];
    const struct pipeline_result *r = pipeline_result();

    packet_init(&pkt, record_session_id(), (uint32_t)(k_uptime_get() / MSEC_PER_SEC),
                record_next_id());
    pkt.temp_centi_c = r->temp_centi_c;
    pkt.a_rms_mm_s2 = r->a_rms_mm_s2;
    pkt.battery_mv = r->battery_mv;
    pkt.reject = (uint8_t)r->reject;
    const size_t len = packet_serialize(&pkt, buf);

    return record_put(buf, len, false, NULL);
}
