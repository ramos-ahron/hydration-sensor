#ifndef STATE_ACTIVE_H
#define STATE_ACTIVE_H

#include "fsm/state_common.h"

#include <stdbool.h>

void state_active_run(state_top_e from);

bool state_active_process_event(state_event_e event);

#endif
