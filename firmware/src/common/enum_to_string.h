#ifndef ENUM_TO_STRING_H
#define ENUM_TO_STRING_H

#include "crash/crash_report.h"
#include "fsm/state_common.h"
#include "safety/safety.h"
#include "ui/led.h"

#ifndef CONFIG_FSM_ENUM_STRINGS

static inline const char *enum_to_string_stub(unsigned int val)
{
    (void)val;
    return "";
}

#define state_to_string(state)          enum_to_string_stub(state)
#define state_event_to_string(event)    enum_to_string_stub(event)
#define led_color_to_string(color)      enum_to_string_stub(color)
#define battery_level_to_string(level)  enum_to_string_stub(level)
#define crash_kind_to_string(kind)      enum_to_string_stub(kind)
#define crash_init_step_to_string(step) enum_to_string_stub(step)

#else

const char *state_to_string(state_top_e state);

const char *state_event_to_string(state_event_e event);

const char *led_color_to_string(led_color_e color);

const char *battery_level_to_string(battery_level_e level);

const char *crash_kind_to_string(crash_kind_e kind);

const char *crash_init_step_to_string(crash_init_step_e step);

#endif

#endif
