#ifndef FAKES_H
#define FAKES_H

#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>
#include <stdint.h>

struct fake_led_request {
    led_prio_e prio;
    led_color_e color;
    led_pattern_e pattern;
    uint32_t period_ms;
    uint32_t duration_ms;
};

struct fake_calls {
    int led_request;
    int led_clear;
    int led_clear_all;
    int ble_init;
    int ble_adv_bonded;
    int ble_adv_pairing;
    int ble_adv_stop;
    int ble_disconnect;
    int ble_send;
    int pipeline_measure;
    int pipeline_process;
    int pipeline_stop;
    int record_init;
    int record_put;
    int record_mark_sent;
    int record_next_unsent;
    int sensor_init;
    int afe_init;
    int afe_stop;
    int safety_init;
    struct fake_led_request led_last;
};

void fake_reset(void);

const struct fake_calls *fake_calls(void);

void fake_battery_level_set(battery_level_e level);

void fake_unsent_set(bool value);

#endif
