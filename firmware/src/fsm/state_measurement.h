#ifndef STATE_MEASUREMENT_H
#define STATE_MEASUREMENT_H

#include "fsm/state_common.h"

#include <stdbool.h>

typedef enum {
    MEASUREMENT_STATE_M_IDLE,
    MEASUREMENT_STATE_MEASURING,
    MEASUREMENT_STATE_PROCESSING,
    MEASUREMENT_STATE_SENSOR_ERROR,
    MEASUREMENT_STATE_RESULT_READY,
    MEASUREMENT_STATE_STORE_LOCAL,
    MEASUREMENT_STATE_STORAGE_ERROR,
} measurement_state_e;

void state_measurement_run(void);

bool state_measurement_process_event(state_event_e event);

bool state_measurement_busy(void);

bool state_measurement_idle(void);

#endif
