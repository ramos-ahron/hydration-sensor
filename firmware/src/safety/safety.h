#ifndef SAFETY_H
#define SAFETY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BATTERY_LEVEL_OK,
    BATTERY_LEVEL_LOW,
    BATTERY_LEVEL_CRITICAL,
} battery_level_e;

typedef enum {
    SAFETY_VBUS_OVERRIDE_OFF,
    SAFETY_VBUS_OVERRIDE_ABSENT,
    SAFETY_VBUS_OVERRIDE_PRESENT,
} safety_vbus_override_e;

#ifdef CONFIG_BENCH_HOOKS
void safety_set_batt_override(uint16_t mv);

void safety_clear_batt_override(void);

void safety_set_vbus_override(safety_vbus_override_e override);
#endif

int safety_init(void);

bool safety_vbus_present(void);

int safety_check(void);

int safety_drive_begin(void);

void safety_drive_feed(void);

void safety_drive_end(void);

uint32_t safety_reset_cause(void);

int battery_mv(void);

battery_level_e battery_level(void);

#endif
