#ifndef UPLINK_H
#define UPLINK_H

#include "fsm/state_common.h"

#include <stdbool.h>
#include <stdint.h>

void uplink_wake(void);

void uplink_connected(void);

void uplink_link_lost(void);

bool uplink_link_up(void);

bool uplink_process_event(state_event_e event);

bool uplink_sleep_period_end(void);

uint32_t uplink_skip_count(void);

#endif
