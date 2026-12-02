#ifndef UPLINK_H
#define UPLINK_H

#include "fsm/state_common.h"

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Give the next connection one sleep period of progress.
 *
 * state_ble_run() calls this function each time the device enters ACTIVE. Call the function from
 * the thread that runs the state machine.
 */
void uplink_wake(void);

/**
 * @brief Clear the send state and cancel a pending retry.
 *
 * The function sets in_flight and tx_stalled to false and cancels tx_retry, a send retry or a
 * read retry. If tx_retry_fn() is already running, it still posts TX_KICK. The next search starts
 * at the oldest record, so a record skipped after a read error gets a new try. The read attempt
 * count does not change. For uplink_sleep_period_end(), a good unsent record may be left until a
 * search finds none.
 *
 * The BLE region calls this function each time it enters a substate. Call the function from the
 * thread that runs the state machine.
 */
void uplink_reset(void);

/**
 * @brief Count a new connection as progress, once.
 *
 * The connection counts as progress for uplink_sleep_period_end() if it has the credit. A call
 * to uplink_wake() and a record marked sent give the credit, and this function uses it. Thus a
 * peer gets one sleep period after it connects to subscribe, and a link that drops and comes
 * back without a delivery cannot hold sleep. The BLE region calls this function each time it
 * enters CONNECTED, after uplink_reset(). Call the function from the thread that runs the state
 * machine.
 */
void uplink_connected(void);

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
 * @brief End the current sleep period, and tell if the Uplink holds sleep for the next one.
 *
 * The Uplink holds sleep when both of these are true:
 * - A good unsent record may be left: no search found none since uplink_reset(), or a record
 *   was stored after the last search that found none. An Unsendable record does not count,
 *   because the Uplink steps past it.
 * - The Uplink made progress in the period that ends: a connection with the credit (see
 *   uplink_connected()), a record marked sent, or a record stored. Skipping an Unsendable
 *   record is not progress, because each new connection skips the same records again.
 *
 * Thus a stalled Uplink stops holding sleep at the end of its first period with no progress, for
 * example when the peer does not subscribe, a TX_DONE is lost, or record_mark_sent() fails each
 * time. The function changes state, so call it exactly once at the end of each period. The state
 * machine calls it for each SLEEP_GUARD in ACTIVE. Call the function from the thread that runs the
 * state machine.
 *
 * @return true when the Uplink holds sleep, and false when it does not.
 */
bool uplink_sleep_period_end(void);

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
