#ifndef FAKES_H
#define FAKES_H

#include "ble/packet.h"
#include "crash/crash_report.h"
#include "pipeline/pipeline.h"
#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct fake_led_request {
    led_prio_e prio;
    led_color_e color;
    led_pattern_e pattern;
    uint32_t period_ms;
    uint32_t duration_ms;
};

struct fake_record_put {
    uint8_t rec[PACKET_SIZE];
    size_t len;
    bool sent;
};

struct fake_failure_record {
    crash_kind_e kind;
    crash_init_step_e step;
    int err;
};

struct fake_calls {
    int led_request;
    int led_clear;
    int led_clear_all;
    int led_clear_prio[LED_PRIO_COUNT];
    int ble_adv_bonded;
    int ble_adv_pairing;
    int ble_adv_stop;
    int ble_adv_resume;
    int ble_disconnect;
    int ble_send;
    int pipeline_measure;
    int pipeline_stop;
    int record_put;
    int crash_init;
    int crash_failure_record;
    uint32_t crash_init_cause_last;
    struct fake_failure_record failure_last;
    struct fake_led_request led_last;
    struct fake_record_put record_put_last;
};

void fake_reset(void);

const struct fake_calls *fake_calls(void);

void fake_battery_level_set(battery_level_e level);

void fake_unsent_set(bool value);

void fake_pipeline_result_set(const struct pipeline_result *result);

void fake_record_put_return_set(int err);

void fake_record_init_return_set(int err);

void fake_afe_init_return_set(int err);

void fake_ble_disconnect_return_set(int err);

void fake_crash_init_return_set(int err);

void fake_reset_cause_set(uint32_t cause);

#endif
