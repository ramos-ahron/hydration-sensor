#include "common/enum_to_string.h"

#ifdef CONFIG_FSM_ENUM_STRINGS

const char *state_to_string(state_top_e value)
{
    switch (value) {
        case STATE_BOOT:
            return "BOOT";
        case STATE_FAULT:
            return "FAULT";
        case STATE_IDLE:
            return "IDLE";
        case STATE_MEASURING:
            return "MEASURING";
        case STATE_PROCESSING:
            return "PROCESSING";
        case STATE_ERROR:
            return "ERROR";
        case STATE_PAIRING:
            return "PAIRING";
        case STATE_SLEEP:
            return "SLEEP";
        case STATE_SHUTDOWN:
            return "SHUTDOWN";
    }
    return "";
}

const char *state_event_to_string(state_event_e value)
{
    switch (value) {
        case STATE_EVENT_BUTTON_SHORT:
            return "BUTTON_SHORT";
        case STATE_EVENT_BUTTON_LONG:
            return "BUTTON_LONG";
        case STATE_EVENT_INIT_OK:
            return "INIT_OK";
        case STATE_EVENT_INIT_FAIL:
            return "INIT_FAIL";
        case STATE_EVENT_SLEEP_GUARD:
            return "SLEEP_GUARD";
        case STATE_EVENT_BATTERY_CRITICAL:
            return "BATTERY_CRITICAL";
        case STATE_EVENT_BATTERY_MARGIN_OK:
            return "BATTERY_MARGIN_OK";
        case STATE_EVENT_AUTO_TRIGGER:
            return "AUTO_TRIGGER";
        case STATE_EVENT_TIMER_TRIGGER:
            return "TIMER_TRIGGER";
        case STATE_EVENT_ACQUIRED_SAMPLES:
            return "ACQUIRED_SAMPLES";
        case STATE_EVENT_SENSOR_FAULT:
            return "SENSOR_FAULT";
        case STATE_EVENT_COMPUTE_DONE:
            return "COMPUTE_DONE";
        case STATE_EVENT_STORE_DONE:
            return "STORE_DONE";
        case STATE_EVENT_WRITE_ERROR:
            return "WRITE_ERROR";
        case STATE_EVENT_CONNECTION_COMPLETE:
            return "CONNECTION_COMPLETE";
        case STATE_EVENT_PAIRING_TIMEOUT:
            return "PAIRING_TIMEOUT";
        case STATE_EVENT_LINK_LOST:
            return "LINK_LOST";
        case STATE_EVENT_LINK_RELEASED:
            return "LINK_RELEASED";
        case STATE_EVENT_BLE_SUBSCRIBED:
            return "BLE_SUBSCRIBED";
        case STATE_EVENT_TX_KICK:
            return "TX_KICK";
        case STATE_EVENT_TX_DONE:
            return "TX_DONE";
        case STATE_EVENT_BATTERY_CHANGED:
            return "BATTERY_CHANGED";
    }
    return "";
}

const char *led_color_to_string(led_color_e value)
{
    switch (value) {
        case LED_OFF:
            return "OFF";
        case LED_RED:
            return "RED";
        case LED_GREEN:
            return "GREEN";
        case LED_YELLOW:
            return "YELLOW";
        case LED_BLUE:
            return "BLUE";
        case LED_MAGENTA:
            return "MAGENTA";
        case LED_CYAN:
            return "CYAN";
        case LED_WHITE:
            return "WHITE";
    }
    return "";
}

const char *battery_level_to_string(battery_level_e value)
{
    switch (value) {
        case BATTERY_LEVEL_OK:
            return "OK";
        case BATTERY_LEVEL_LOW:
            return "LOW";
        case BATTERY_LEVEL_CRITICAL:
            return "CRITICAL";
    }
    return "";
}

const char *crash_kind_to_string(crash_kind_e value)
{
    switch (value) {
        case CRASH_KIND_NONE:
            return "NONE";
        case CRASH_KIND_FATAL_ERROR:
            return "FATAL_ERROR";
        case CRASH_KIND_WATCHDOG:
            return "WATCHDOG";
        case CRASH_KIND_LOCKUP:
            return "LOCKUP";
        case CRASH_KIND_SENSOR_FAULT:
            return "SENSOR_FAULT";
        case CRASH_KIND_WRITE_ERROR:
            return "WRITE_ERROR";
        case CRASH_KIND_INIT_FAIL:
            return "INIT_FAIL";
        case CRASH_KIND_COUNT:
            return "";
    }
    return "";
}

const char *crash_init_step_to_string(crash_init_step_e value)
{
    switch (value) {
        case CRASH_INIT_STEP_NONE:
            return "NONE";
        case CRASH_INIT_STEP_SAFETY:
            return "SAFETY";
        case CRASH_INIT_STEP_RECORD:
            return "RECORD";
        case CRASH_INIT_STEP_BLE:
            return "BLE";
        case CRASH_INIT_STEP_SENSOR:
            return "SENSOR";
        case CRASH_INIT_STEP_AFE:
            return "AFE";
        case CRASH_INIT_STEP_COUNT:
            return "";
    }
    return "";
}

#endif
