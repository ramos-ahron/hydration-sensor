#ifndef UPLINK_H
#define UPLINK_H

#include "fsm/state_common.h"

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Clear the send state and cancel a pending retry.
 *
 * The function sets sync_sending and tx_stalled to false and cancels tx_retry, a send retry or a
 * read retry. If tx_retry_fn() is already running, it still posts TX_KICK. The next search starts
 * at the oldest record, so a record skipped after a read error gets a new try. The read attempt
 * count does not change.
 *
 * The BLE region calls this function each time it enters a substate. Call the function from the
 * thread that runs the state machine.
 */
void uplink_reset(void);

/**
 * @brief Process a TX event of the Uplink.
 *
 * The BLE region calls this function only while it is CONNECTED. The function uses TX_KICK,
 * BLE_SUBSCRIBED and TX_DONE when they fit the send state, and sends the unsent records one at a
 * time, oldest first. Call the function from the thread that runs the state machine.
 *
 * @param[in] event  Event to process.
 *
 * @return true when the Uplink used the event, and false when it did not.
 */
bool uplink_process_event(state_event_e event);

/**
 * @brief Count the Unsendable records that the Uplink skipped since boot. This is a test hook.
 *
 * The count is in RAM only. No shell command and no log line reads it. A record that is skipped
 * again after a new connection counts again. Call the function from the thread that runs the
 * state machine.
 *
 * @return Number of skips since boot.
 */
uint32_t uplink_skip_count(void);

#endif  // UPLINK_H
