#ifndef STATE_PROCESSING_H
#define STATE_PROCESSING_H

#include "fsm/state_common.h"

#include <stdbool.h>

void state_processing_run(state_top_e from);

bool state_processing_process_event(state_event_e *event);

int state_processing_store_result(void);

#endif
