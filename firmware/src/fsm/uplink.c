#include "ble/ble_service.h"
#include "ble/packet.h"
#include "fsm/state_machine.h"
#include "fsm/uplink.h"
#include "storage/record.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#define TX_RETRY_MS   10
#define READ_RETRY_MS 100
#define READ_ATTEMPTS 3

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

static bool in_flight;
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

/*
 * Sleep period state, in RAM only. The FSM thread owns it. uplink_sleep_period_end() reads it and
 * starts a new period.
 */
static bool drained;           // The last search found no unsent record.
static uint16_t drained_next;  // record_next_id() when drained was set.
static bool progressed;        // Progress in this period, other than a stored record.
static uint16_t period_next;   // record_next_id() at the start of this period.
static bool connect_credit;    // The next connection counts as progress.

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
 * @brief Queue the fragments of the record in flight.
 *
 * The function sends from fragment tx_frag. If ble_send() returns -ENOMEM, the function sets
 * tx_stalled and posts TX_KICK again after TX_RETRY_MS. If ble_send() returns a different error,
 * the function clears in_flight. The next TX_KICK then starts again from the record in
 * flight, which is still unsent.
 */
static void send_frags(void)
{
    const int err = ble_send(tx_buf, tx_len, tx_rec.session_id, tx_rec.sequence, &tx_frag);

    tx_stalled = err == -ENOMEM;
    if (tx_stalled) {
        (void)k_work_reschedule(&tx_retry, K_MSEC(TX_RETRY_MS));
    } else if (err) {
        in_flight = false;  // No link, not subscribed, or a send error. The next kick tries again.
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
 * When no unsent record is left, the function clears in_flight, sets drained and sends nothing.
 * The record in flight stays unsent in the log until the TX_DONE handler marks it sent. Thus if
 * the link goes down, the BLE region sends the record again after the next connection.
 */
static void send_next_unsent(void)
{
    int err;

    in_flight = false;
    while (!in_flight) {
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
            // -ENOENT: no unsent record is left.
            drained = true;
            drained_next = record_next_id();
            return;
        } else {
            read_fails = 0;
            tx_from = tx_id;
            err = packet_parse(tx_buf, tx_len, &tx_rec);
            if (err) {
                skip_record(tx_id, "parse", err);
            } else {
                in_flight = true;
            }
        }
    }
    tx_frag = 0;
    send_frags();
}

void uplink_wake(void)
{
    connect_credit = true;
}

void uplink_reset(void)
{
    in_flight = false;
    tx_stalled = false;
    drained = false;
    (void)k_work_cancel_delayable(&tx_retry);
    atomic_clear(&read_wait);
    // Each connection searches from the oldest record. A read error is transient (GLOSSARY.md
    // "Unsendable record"), so a record skipped after a read error gets a new chance.
    tx_from = (uint16_t)(record_next_id() - record_count());
}

void uplink_connected(void)
{
    // A link that drops and comes back without a delivery gets no new credit, so it cannot hold
    // sleep without end.
    if (connect_credit) {
        connect_credit = false;
        progressed = true;
    }
}

bool uplink_process_event(state_event_e event)
{
    if ((event == STATE_EVENT_TX_KICK || event == STATE_EVENT_BLE_SUBSCRIBED) && !in_flight) {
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
    if (event == STATE_EVENT_TX_DONE && in_flight && !tx_stalled) {
        if (record_mark_sent(tx_id) != 0) {
            LOG_WRN("record %u gone before marked", tx_id);
        } else {
            progressed = true;
            connect_credit = true;
        }
        send_next_unsent();
        return true;
    }
    return false;
}

bool uplink_sleep_period_end(void)
{
    const uint16_t next = record_next_id();
    // A record stored after the last search is unsent, also before its TX_KICK arrives.
    const bool unsent = !drained || next != drained_next;
    const bool moved = progressed || next != period_next;

    progressed = false;
    period_next = next;
    return unsent && moved;
}

uint32_t uplink_skip_count(void)
{
    return skip_count;
}
