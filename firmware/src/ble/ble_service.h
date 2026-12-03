#ifndef BLE_SERVICE_H
#define BLE_SERVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int ble_init(void);

void ble_adv_bonded(void);

void ble_adv_pairing(void);

void ble_adv_stop(void);

void ble_disconnect(void);

bool ble_subscribed(void);

int ble_send(const uint8_t *rec, size_t len, uint16_t session_id, uint16_t sequence, size_t *frag);

#endif
