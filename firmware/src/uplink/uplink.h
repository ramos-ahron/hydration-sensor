#ifndef UPLINK_H
#define UPLINK_H

#include "fsm/state_common.h"

#include <stdbool.h>
#include <stdint.h>

void uplink_grant_wake_credit(void);

void uplink_connected(void);

void uplink_link_lost(void);

bool uplink_link_up(void);

bool uplink_process_event(state_event_e event);

bool uplink_end_sleep_period(void);

uint32_t uplink_skip_count(void);

#endif
