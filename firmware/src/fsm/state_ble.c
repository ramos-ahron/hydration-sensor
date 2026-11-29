#include "ble/ble_service.h"
#include "ble/packet.h"
#include "common/enum_to_string.h"
#include "fsm/state_ble.h"
#include "fsm/state_machine.h"
#include "storage/record.h"
#include "ui/led.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/atomic.h>

#define TX_RETRY_MS   10
#define READ_RETRY_MS 100
#define READ_ATTEMPTS 3

struct ble_transition {
    ble_state_e from;
    state_event_e event;
    ble_state_e to;
};

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

static const struct ble_transition ble_transitions[] = {
    { BLE_STATE_BLE_IDLE, STATE_EVENT_BUTTON_LONG, BLE_STATE_PAIRING },
    { BLE_STATE_BLE_IDLE, STATE_EVENT_CONNECTION_COMPLETE, BLE_STATE_CONNECTED },
    { BLE_STATE_PAIRING, STATE_EVENT_BUTTON_SHORT, BLE_STATE_BLE_IDLE },
    { BLE_STATE_PAIRING, STATE_EVENT_CONNECTION_COMPLETE, BLE_STATE_CONNECTED },
    { BLE_STATE_PAIRING, STATE_EVENT_PAIRING_TIMEOUT, BLE_STATE_BLE_IDLE },
    { BLE_STATE_CONNECTED, STATE_EVENT_BUTTON_LONG, BLE_STATE_BLE_IDLE },
    { BLE_STATE_CONNECTED, STATE_EVENT_LINK_LOST, BLE_STATE_DISCONNECTED },
    { BLE_STATE_DISCONNECTED, STATE_EVENT_BLE_IDLE, BLE_STATE_BLE_IDLE },
};

static ble_state_e ble_state;
static bool sync_sending;
static bool tx_stalled;
static uint8_t tx_buf[RECORD_MAX_LEN];
static size_t tx_len;
static size_t tx_frag;
static uint16_t tx_id;
static struct packet tx_rec;

/*
 * Uplink skip state, in RAM only. The FSM thread owns tx_from, read_fail_id, read_fails and
 * skip_count. read_wait is set by the FSM thread and cleared by tx_retry_fn() on the system work
 * queue, so it is atomic.
 */
static uint16_t tx_from;       // ID where the next search for an unsent record starts.
static uint16_t read_fail_id;  // Record whose reads failed last.
static uint8_t read_fails;     // Failed reads of read_fail_id in a row.
static uint32_t skip_count;    // Unsendable records skipped since boot. Only a test reads it.
static atomic_t read_wait;     // A read retry waits for tx_retry.

/**
 * @brief Post TX_KICK to the state machine when the tx_retry delay expires.
 *
 * The system work queue calls this function. The function ends the wait of a read retry and posts
 * the event, so the TX_KICK reads again.
 *
 * @param[in] work  Work item. The function does not use this value.
 */
static void tx_retry_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    atomic_clear(&read_wait);
    fsm_post(STATE_EVENT_TX_KICK);
}
static K_WORK_DELAYABLE_DEFINE(tx_retry, tx_retry_fn);

/**
 * @brief Clear the send state and cancel a pending retry.
 *
 * The function sets sync_sending and tx_stalled to false and cancels tx_retry, a send retry or a
 * read retry. If tx_retry_fn() is already running, it still posts TX_KICK. The next search starts
 * at the oldest record, so a record skipped after a read error gets a new try. The read attempt
 * count does not change.
 */
static void sync_reset(void)
{
    sync_sending = false;
    tx_stalled = false;
    (void)k_work_cancel_delayable(&tx_retry);
    atomic_clear(&read_wait);
    // Each connection searches from the oldest record. A read error is transient (GLOSSARY.md
    // "Unsendable record"), so a record skipped after a read error gets a new chance.
    tx_from = (uint16_t)(record_next_id() - record_count());
}

/**
 * @brief Enter a BLE substate.
 *
 * The function asserts that the transition is legal. Then it stores @p to as the current BLE
 * state.
 *
 * @param[in] from  State that the BLE region leaves. Only the assertions use this value.
 * @param[in] to    State that the BLE region enters.
 */
static void ble_enter(ble_state_e from, ble_state_e to)
{
    ARG_UNUSED(from);

    fsm_timer_stop(FSM_TIMER_PAIRING);
    led_clear(LED_PRIO_BLE);
    sync_reset();

    switch (to) {
        case BLE_STATE_BLE_IDLE:
            __ASSERT(from == BLE_STATE_BLE_IDLE
                         || from == BLE_STATE_PAIRING
                         || from == BLE_STATE_CONNECTED
                         || from == BLE_STATE_DISCONNECTED,
                     "BLE_IDLE entered from %d", from);
            ble_disconnect();
            ble_adv_bonded();
            break;
        case BLE_STATE_PAIRING:
            __ASSERT(from == BLE_STATE_BLE_IDLE, "PAIRING entered from %d", from);
            ble_adv_pairing();
            led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW, 0, 0);
            fsm_timer_start(FSM_TIMER_PAIRING, STATE_EVENT_PAIRING_TIMEOUT,
                            CONFIG_PAIRING_TIMEOUT_S * MSEC_PER_SEC);
            break;
        case BLE_STATE_CONNECTED:
            __ASSERT(from == BLE_STATE_PAIRING || from == BLE_STATE_BLE_IDLE,
                     "CONNECTED entered from %d", from);
            led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE, 0, 0);
            fsm_post(STATE_EVENT_TX_KICK);
            break;
        case BLE_STATE_DISCONNECTED:
            __ASSERT(from == BLE_STATE_CONNECTED, "DISCONNECTED entered from %d", from);
            fsm_post(STATE_EVENT_BLE_IDLE);
            break;
    }
    ble_state = to;
}

/**
 * @brief Queue the fragments of the record in flight.
 *
 * The function sends from fragment tx_frag. If ble_send() returns -ENOMEM, the function sets
 * tx_stalled and posts TX_KICK again after TX_RETRY_MS. If ble_send() returns a different error,
 * the function clears sync_sending. The next TX_KICK then starts again from the record in
 * flight, which is still unsent.
 */
static void send_frags(void)
{
    const int err = ble_send(tx_buf, tx_len, tx_rec.session_id, tx_rec.sequence, &tx_frag);

    tx_stalled = err == -ENOMEM;
    if (tx_stalled) {
        (void)k_work_reschedule(&tx_retry, K_MSEC(TX_RETRY_MS));
    } else if (err) {
        sync_sending =
            false;  // No link, not subscribed, or a send error. The next kick tries again.
    }
}

/**
 * @brief Step past an Unsendable record.
 *
 * The function logs a warning with the record ID and the cause, adds 1 to skip_count, ends the
 * read attempts and moves tx_from after the record. The record stays unsent in the log.
 *
 * @param[in] id     ID of the Unsendable record.
 * @param[in] cause  "read" or "parse".
 * @param[in] err    Error from record_next_unsent() or packet_parse().
 */
static void skip_record(uint16_t id, const char *cause, int err)
{
    LOG_WRN("record %u skipped: %s error %d", id, cause, err);
    skip_count++;
    // A read error is transient (GLOSSARY.md "Unsendable record"), so after the next connection the
    // record gets READ_ATTEMPTS new reads.
    read_fails = 0;
    tx_from = (uint16_t)(id + 1);
}

/**
 * @brief Send the oldest unsent record at or after tx_from (capstone 4.5.1 "Local copy").
 *
 * Only one record is in flight at a time. The function steps past an Unsendable record
 * (see skip_record()) and goes on with the next one:
 * - A record that does not parse is skipped at once. Old packet formats are not converted
 *   (docs/adr/0002).
 * - A read error is tried READ_ATTEMPTS times in total, READ_RETRY_MS apart, through tx_retry.
 *   Then the record is skipped. The attempt count is per record ID. A successful read and a
 *   new ID set it to 0.
 *
 * When no unsent record is left, the function clears sync_sending and sends nothing. The record
 * in flight stays unsent in the log until the TX_DONE handler marks it sent. Thus if the link
 * goes down, the BLE region sends the record again after the next connection.
 */
static void send_next_unsent(void)
{
    int err;

    sync_sending = false;
    while (!sync_sending) {
        err = record_next_unsent(tx_from, tx_buf, &tx_len, &tx_id);
        if (err == -EIO) {
            if (tx_id != read_fail_id) {
                read_fail_id = tx_id;
                read_fails = 0;
            }
            read_fails++;
            if (read_fails < READ_ATTEMPTS) {
                atomic_set(&read_wait, 1);
                (void)k_work_reschedule(&tx_retry, K_MSEC(READ_RETRY_MS));
                return;
            }
            skip_record(tx_id, "read", err);
        } else if (err) {
            return;  // -ENOENT: no unsent record is left.
        } else {
            read_fails = 0;
            tx_from = tx_id;
            err = packet_parse(tx_buf, tx_len, &tx_rec);
            if (err) {
                skip_record(tx_id, "parse", err);
            } else {
                sync_sending = true;
            }
        }
    }
    tx_frag = 0;
    send_frags();
}

void state_ble_run(void)
{
    ble_enter(BLE_STATE_BLE_IDLE, BLE_STATE_BLE_IDLE);
    LOG_INF("BLE start -> %s", ble_state_to_string(ble_state));
}

bool state_ble_process_event(state_event_e event, bool measurement_busy)
{
    if (event == STATE_EVENT_BUTTON_LONG && measurement_busy) {
        return false;
    }

    if (ble_state == BLE_STATE_CONNECTED) {
        if ((event == STATE_EVENT_TX_KICK || event == STATE_EVENT_BLE_SUBSCRIBED)
            && !sync_sending) {
            // While a read retry waits, only the TX_KICK from tx_retry_fn() reads again.
            if (!atomic_get(&read_wait)) {
                send_next_unsent();
            }
            return true;
        }
        if (event == STATE_EVENT_TX_KICK && tx_stalled) {
            send_frags();
            return true;
        }
        if (event == STATE_EVENT_TX_DONE && sync_sending && !tx_stalled) {
            if (record_mark_sent(tx_id) != 0) {
                LOG_WRN("record %u gone before marked", tx_id);
            }
            send_next_unsent();
            return true;
        }
    }

    for (size_t i = 0; i < ARRAY_SIZE(ble_transitions); i++) {
        const struct ble_transition *t = &ble_transitions[i];
        if (t->from == ble_state && t->event == event) {
            LOG_INF("%s -> %s (%s)", ble_state_to_string(t->from), ble_state_to_string(t->to),
                    state_event_to_string(event));
            ble_enter(t->from, t->to);
            return true;
        }
    }
    return false;
}

bool state_ble_pairing(void)
{
    return ble_state == BLE_STATE_PAIRING;
}

/**
 * @brief Count the Unsendable records that the Uplink skipped since boot. This is a test hook.
 *
 * The count is in RAM only. No shell command and no log line reads it. A record that is skipped
 * again after a new connection counts again. Call the function from the thread that runs the
 * state machine.
 *
 * @return Number of skips since boot.
 */
uint32_t state_ble_skip_count(void)
{
    return skip_count;
}
