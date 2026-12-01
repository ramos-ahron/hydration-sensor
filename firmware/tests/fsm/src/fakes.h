#ifndef FAKES_H
#define FAKES_H

#include "safety/safety.h"
#include "ui/led.h"

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief One call to led_request(), as the LED fake recorded it.
 */
struct fake_led_request {
    led_prio_e prio;
    led_color_e color;
    led_pattern_e pattern;
    uint32_t period_ms;
    uint32_t duration_ms;
};

/**
 * @brief Calls that the fakes recorded since the last fake_reset().
 *
 * Each counter holds the number of calls to the leaf function of the same name.
 */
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
    /** The last request that led_request() got. Valid when @c led_request is not 0. */
    struct fake_led_request led_last;
};

/**
 * @brief Clear the recorded calls, set the battery level to OK and empty the fake Log.
 */
void fake_reset(void);

/**
 * @brief Get the calls that the fakes recorded.
 *
 * @return The recorded calls. The value is valid until the next fake_reset().
 */
const struct fake_calls *fake_calls(void);

/**
 * @brief Set the level that battery_level() returns.
 *
 * The function does not post STATE_EVENT_BATTERY_CHANGED. The test gives that event to the
 * state machine itself.
 *
 * @param[in] level  Level to return.
 */
void fake_battery_level_set(battery_level_e level);

/**
 * @brief Set whether the fake Log holds an unsent Record.
 *
 * When @p value is true, record_next_unsent() returns one good Record with ID 0 for any start
 * ID. record_mark_sent() does not change the setting.
 *
 * @param[in] value  true for one unsent Record, false for none.
 */
void fake_unsent_set(bool value);

#endif  // FAKES_H
