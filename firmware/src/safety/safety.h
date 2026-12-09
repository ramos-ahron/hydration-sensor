#ifndef SAFETY_H
#define SAFETY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BATTERY_LEVEL_OK,
    BATTERY_LEVEL_LOW,
    BATTERY_LEVEL_CRITICAL,
} battery_level_e;

#ifdef CONFIG_BENCH_HOOKS
void safety_set_batt_override(int mv);

void safety_set_vbus_override(int v);
#endif

int safety_init(void);

bool safety_vbus_present(void);

int safety_check(void);

int safety_drive_begin(void);

void safety_drive_feed(void);

void safety_drive_end(void);

bool safety_reset_was_watchdog(void);

uint32_t safety_reset_cause(void);

int battery_mv(void);

battery_level_e battery_level(void);

#endif
