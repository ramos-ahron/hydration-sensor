#ifndef STATE_SHUTDOWN_H
#define STATE_SHUTDOWN_H

#include "fsm/state_common.h"

#include <stdbool.h>

void state_shutdown_run(state_top_e from);

bool state_shutdown_process_event(state_event_e *event);

#endif
