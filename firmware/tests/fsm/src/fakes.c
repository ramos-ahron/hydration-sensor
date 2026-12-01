/*
 * Recorder fakes for the leaf modules that the state machine calls: led, ble_service, pipeline,
 * record, sensor, afe and the safety functions. Each fake counts its calls and does no work. A
 * fake that can fail returns success, so INIT ends with INIT_OK. battery_level() returns the level
 * that the test sets with fake_battery_level_set(). record_next_unsent() returns -ENOENT, or one
 * fixed good Record after fake_unsent_set(true).
 *
 * Only the ztest thread calls these functions, so they do not lock.
 */

#include "ble/ble_service.h"
#include "ble/packet.h"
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
static const struct pipeline_result no_result;

void fake_reset(void)
{
    memset(&calls, 0, sizeof(calls));
    battery = BATTERY_LEVEL_OK;
    unsent = false;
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
    ARG_UNUSED(prio);
    calls.led_clear++;
}

void led_clear_all(void)
{
    calls.led_clear_all++;
}

int ble_init(void)
{
    calls.ble_init++;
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

void ble_disconnect(void)
{
    calls.ble_disconnect++;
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
    calls.pipeline_process++;
}

const struct pipeline_result *pipeline_result(void)
{
    return &no_result;
}

void pipeline_stop(void)
{
    calls.pipeline_stop++;
}

int record_init(void)
{
    calls.record_init++;
    return 0;
}

int record_put(const uint8_t *rec, size_t len, bool sent, uint16_t *id)
{
    ARG_UNUSED(rec);
    ARG_UNUSED(len);
    ARG_UNUSED(sent);
    ARG_UNUSED(id);
    calls.record_put++;
    return 0;
}

uint16_t record_next_id(void)
{
    return 0;
}

int record_mark_sent(uint16_t id)
{
    ARG_UNUSED(id);
    calls.record_mark_sent++;
    return 0;
}

int record_next_unsent(uint16_t from, uint8_t *rec, size_t *len, uint16_t *id)
{
    struct packet pkt;

    ARG_UNUSED(from);
    calls.record_next_unsent++;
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
    calls.sensor_init++;
    return 0;
}

int afe_init(void)
{
    calls.afe_init++;
    return 0;
}

int afe_stop(void)
{
    calls.afe_stop++;
    return 0;
}

int safety_init(void)
{
    calls.safety_init++;
    return 0;
}

bool safety_reset_was_watchdog(void)
{
    return false;
}

battery_level_e battery_level(void)
{
    return battery;
}
