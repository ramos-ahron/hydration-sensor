#ifndef ENUM_TO_STRING_H
#define ENUM_TO_STRING_H

#include "fsm/state_ble.h"
#include "fsm/state_common.h"
#include "fsm/state_measurement.h"
#include "safety/safety.h"
#include "ui/led.h"

#ifndef CONFIG_FSM_ENUM_STRINGS

static inline const char *enum_to_string_stub(unsigned int val)
{
    (void)val;
    return "";
}

#define state_to_string(state)             enum_to_string_stub(state)
#define state_event_to_string(event)       enum_to_string_stub(event)
#define led_color_to_string(color)         enum_to_string_stub(color)
#define measurement_state_to_string(state) enum_to_string_stub(state)
#define ble_state_to_string(state)         enum_to_string_stub(state)
#define battery_level_to_string(level)     enum_to_string_stub(level)

#else

const char *state_to_string(state_top_e state);

const char *state_event_to_string(state_event_e event);

const char *led_color_to_string(led_color_e color);

const char *measurement_state_to_string(measurement_state_e state);

const char *ble_state_to_string(ble_state_e state);

const char *battery_level_to_string(battery_level_e level);

#endif

#endif
