#ifndef STATE_IDLE_H
#define STATE_IDLE_H

#include "fsm/state_common.h"

#include <stdbool.h>

void state_idle_run(state_top_e from);

bool state_idle_process_event(state_event_e *event);

#endif
