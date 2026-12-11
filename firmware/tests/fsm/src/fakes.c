#include "ble/ble_service.h"
#include "ble/packet.h"
#include "crash/crash.h"
#include "fakes.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "sensors/afe.h"
#include "sensors/sensor.h"
#include "storage/record.h"
#include "ui/led.h"

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

static struct fake_calls calls;
static battery_level_e battery = BATTERY_LEVEL_OK;
static bool unsent;
static struct pipeline_result result;
static int record_put_err;
static int record_init_err;
static int afe_init_err;
static int ble_disconnect_err;
static int crash_init_err;
static uint32_t reset_cause;

void fake_reset(void)
{
    memset(&calls, 0, sizeof(calls));
    battery = BATTERY_LEVEL_OK;
    unsent = false;
    memset(&result, 0, sizeof(result));
    record_put_err = 0;
    record_init_err = 0;
    afe_init_err = 0;
    ble_disconnect_err = -ENOTCONN;
    crash_init_err = 0;
    reset_cause = 0;
}

const struct fake_calls *fake_calls(void)
{
    return &calls;
}

void fake_battery_level_set(battery_level_e level)
{
    battery = level;
}

void fake_unsent_set(bool value)
{
    unsent = value;
}

void fake_pipeline_result_set(const struct pipeline_result *r)
{
    result = *r;
}

void fake_record_put_return_set(int err)
{
    record_put_err = err;
}

void fake_record_init_return_set(int err)
{
    record_init_err = err;
}

void fake_afe_init_return_set(int err)
{
    afe_init_err = err;
}

void fake_ble_disconnect_return_set(int err)
{
    ble_disconnect_err = err;
}

void fake_crash_init_return_set(int err)
{
    crash_init_err = err;
}

void fake_reset_cause_set(uint32_t cause)
{
    reset_cause = cause;
}

void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms)
{
    calls.led_request++;
    calls.led_last = (struct fake_led_request){
        .prio = prio,
        .color = color,
        .pattern = pattern,
        .period_ms = period_ms,
        .duration_ms = duration_ms,
    };
}

void led_clear(led_prio_e prio)
{
    calls.led_clear++;
    if ((unsigned int)prio < LED_PRIO_COUNT) {
        calls.led_clear_prio[prio]++;
    }
}

void led_clear_all(void)
{
    calls.led_clear_all++;
}

int ble_init(void)
{
    return 0;
}

void ble_adv_bonded(void)
{
    calls.ble_adv_bonded++;
}

void ble_adv_pairing(void)
{
    calls.ble_adv_pairing++;
}

void ble_adv_stop(void)
{
    calls.ble_adv_stop++;
}

void ble_adv_resume(void)
{
    calls.ble_adv_resume++;
}

int ble_disconnect(void)
{
    calls.ble_disconnect++;
    return ble_disconnect_err;
}

int ble_send(const uint8_t *rec, size_t len, uint16_t session_id, uint16_t sequence, size_t *frag)
{
    ARG_UNUSED(rec);
    ARG_UNUSED(len);
    ARG_UNUSED(session_id);
    ARG_UNUSED(sequence);
    ARG_UNUSED(frag);
    calls.ble_send++;
    return -ENOTCONN;
}

void pipeline_measure(void)
{
    calls.pipeline_measure++;
}

void pipeline_process(void)
{
}

const struct pipeline_result *pipeline_result(void)
{
    return &result;
}

void pipeline_stop(void)
{
    calls.pipeline_stop++;
}

int record_init(void)
{
    return record_init_err;
}

int record_put(const uint8_t *rec, size_t len, bool sent, uint16_t *id)
{
    ARG_UNUSED(id);
    calls.record_put++;
    calls.record_put_last.len = len;
    calls.record_put_last.sent = sent;
    memcpy(calls.record_put_last.rec, rec, MIN(len, sizeof(calls.record_put_last.rec)));
    return record_put_err;
}

uint16_t record_next_id(void)
{
    return 0;
}

uint16_t record_oldest_id(void)
{
    return 0;
}

int record_mark_sent(uint16_t id)
{
    ARG_UNUSED(id);
    return 0;
}

int record_next_unsent(uint16_t from, uint8_t *rec, size_t *len, uint16_t *id)
{
    struct packet pkt;

    ARG_UNUSED(from);
    if (!unsent) {
        return -ENOENT;
    }
    packet_init(&pkt, 0, 0, 0);
    *len = packet_serialize(&pkt, rec);
    *id = 0;
    return 0;
}

uint16_t record_count(void)
{
    return 0;
}

uint16_t record_session_id(void)
{
    return 0;
}

int sensor_init(void)
{
    return 0;
}

int afe_init(void)
{
    return afe_init_err;
}

int afe_stop(void)
{
    return 0;
}

int safety_init(void)
{
    return 0;
}

uint32_t safety_reset_cause(void)
{
    return reset_cause;
}

int crash_init(uint32_t cause)
{
    calls.crash_init++;
    calls.crash_init_cause_last = cause;
    return crash_init_err;
}

int crash_failure_record(crash_kind_e kind, crash_init_step_e step, int err)
{
    calls.crash_failure_record++;
    calls.failure_last = (struct fake_failure_record){ kind, step, err };
    return 0;
}

battery_level_e battery_level(void)
{
    return battery;
}
