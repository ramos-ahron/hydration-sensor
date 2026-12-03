#ifndef LED_H
#define LED_H

#include <stdint.h>

typedef enum {
    LED_OFF = 0,
    LED_RED = 1,
    LED_GREEN = 2,
    LED_YELLOW = LED_RED | LED_GREEN,
    LED_BLUE = 4,
    LED_MAGENTA = LED_RED | LED_BLUE,
    LED_CYAN = LED_GREEN | LED_BLUE,
    LED_WHITE = LED_RED | LED_GREEN | LED_BLUE,
} led_color_e;

typedef enum {
    LED_PAT_STEADY,
    LED_PAT_SLOW,
    LED_PAT_FAST,
    LED_PAT_TRIPLE,
    LED_PAT_BEAT,
    LED_PAT_COUNT,
} led_pattern_e;

typedef enum {
    LED_PRIO_FAULT,
    LED_PRIO_STORAGE,
    LED_PRIO_BLE,
    LED_PRIO_MEASURE,
    LED_PRIO_RESULT,
    LED_PRIO_BATTERY,
    LED_PRIO_POWER,
    LED_PRIO_COUNT,
} led_prio_e;

void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms);

void led_clear(led_prio_e prio);

void led_clear_all(void);

led_color_e led_current(void);

#endif
