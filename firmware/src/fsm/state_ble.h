#ifndef STATE_BLE_H
#define STATE_BLE_H

#include "fsm/state_common.h"

#include <stdbool.h>

typedef enum {
    BLE_STATE_BLE_IDLE,
    BLE_STATE_PAIRING,
    BLE_STATE_CONNECTED,
    BLE_STATE_DISCONNECTED,
} ble_state_e;

void state_ble_run(void);

bool state_ble_process_event(state_event_e event, bool measurement_busy);

bool state_ble_pairing(void);

bool state_ble_sleep_period_end(void);

#endif
