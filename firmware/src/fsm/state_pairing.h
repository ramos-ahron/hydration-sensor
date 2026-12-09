#ifndef STATE_PAIRING_H
#define STATE_PAIRING_H

#include "fsm/state_common.h"

#include <stdbool.h>

void state_pairing_run(state_top_e from);

bool state_pairing_process_event(state_event_e *event);

#endif
