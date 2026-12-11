#include "ble/ble_service.h"
#include "ble/packet.h"
#include "fsm/fsm_post.h"
#include "storage/record.h"
#include "uplink/uplink.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#define TX_RETRY_MS   10
#define READ_RETRY_MS 100
#define READ_ATTEMPTS 3
#define MARK_ATTEMPTS 3

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

static bool link_up;
static bool in_flight;
static bool tx_stalled;
static uint8_t tx_buf[RECORD_MAX_LEN];
static size_t tx_len;
static size_t tx_frag;
static uint16_t tx_id;
static struct packet tx_rec;

static uint16_t tx_from;
static uint16_t read_fail_id;
static uint8_t read_fails;
static uint8_t mark_fails;
static uint32_t skip_count;
static atomic_t read_wait;

static bool drained;
static uint16_t drained_next;
static bool progressed;
static uint16_t period_next;
static bool connect_credit;

static void tx_retry_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    atomic_clear(&read_wait);
    fsm_post(STATE_EVENT_TX_KICK);
}
static K_WORK_DELAYABLE_DEFINE(tx_retry, tx_retry_fn);

static void send_frags(void)
{
    const int err = ble_send(tx_buf, tx_len, tx_rec.session_id, tx_rec.sequence, &tx_frag);

    tx_stalled = err == -ENOMEM;
    if (tx_stalled) {
        (void)k_work_reschedule(&tx_retry, K_MSEC(TX_RETRY_MS));
    } else if (err) {
        in_flight = false;
    }
}

static void skip_record(uint16_t id, const char *cause, int err)
{
    LOG_WRN("record %u skipped: %s error %d", id, cause, err);
    skip_count++;
    read_fails = 0;
    tx_from = (uint16_t)(id + 1);
}

static void mark_sent(void)
{
    const int err = record_mark_sent(tx_id);

    if (!err) {
        mark_fails = 0;
        progressed = true;
        connect_credit = true;
        return;
    }
    mark_fails++;
    LOG_WRN("record %u not marked sent (err %d), attempt %u of %d", tx_id, err, mark_fails,
            MARK_ATTEMPTS);
    if (mark_fails >= MARK_ATTEMPTS) {
        mark_fails = 0;
        skip_record(tx_id, "mark", err);
    }
}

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

static void reset(void)
{
    in_flight = false;
    mark_fails = 0;
    tx_stalled = false;
    drained = false;
    (void)k_work_cancel_delayable(&tx_retry);
    atomic_clear(&read_wait);
    tx_from = record_oldest_id();
}

void uplink_grant_wake_credit(void)
{
    connect_credit = true;
}

void uplink_connected(void)
{
    reset();
    link_up = true;
    if (connect_credit) {
        connect_credit = false;
        progressed = true;
    }
    fsm_post(STATE_EVENT_TX_KICK);
}

void uplink_link_lost(void)
{
    reset();
    link_up = false;
}

bool uplink_link_up(void)
{
    return link_up;
}

bool uplink_process_event(state_event_e event)
{
    if (!link_up) {
        return false;
    }
    if ((event == STATE_EVENT_TX_KICK || event == STATE_EVENT_BLE_SUBSCRIBED) && !in_flight) {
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
        mark_sent();
        send_next_unsent();
        return true;
    }
    return false;
}

bool uplink_end_sleep_period(void)
{
    const uint16_t next = record_next_id();
    const bool unsent = !drained || next != drained_next;
    const bool moved = progressed || next != period_next;

    progressed = false;
    period_next = next;
    return link_up && unsent && moved;
}

uint32_t uplink_skip_count(void)
{
    return skip_count;
}
