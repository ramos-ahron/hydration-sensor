#include "ble/ble_service.h"
#include "ble/packet.h"
#include "fsm/state_ble.h"
#include "fsm/state_machine.h"
#include "fsm/uplink.h"
#include "storage/record.h"
#include "ui/led.h"

#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#define SLOTS         CONFIG_RECORD_SLOTS
#define ROOT          CONFIG_RECORD_SETTINGS_ROOT
#define MAX_SENDS     16
#define MAX_EVENTS    64
#define GOOD          3
#define READ_RETRY_MS 100
#define READ_ATTEMPTS 3

LOG_MODULE_REGISTER(fsm, LOG_LEVEL_INF);

static const uint8_t v2_rec[] = { 0x02, 0x0f, 0x00, 0x18, 0x00, 0x00, 0x00, 0x11, 0x00,
                                  0x5a, 0x09, 0x00, 0x80, 0xc4, 0x0b, 0xa3, 0xc0 };

static uint16_t sent_seq[MAX_SENDS];
static size_t sends;
static int send_err;
static size_t tx_dones;
static atomic_t posts_dropped;
K_MSGQ_DEFINE(posted, sizeof(state_event_e), 16, 4);

static uint16_t put_good(void)
{
    const uint16_t next = record_next_id();
    uint8_t buf[PACKET_SIZE];
    struct packet pkt;
    uint16_t id;

    packet_init(&pkt, record_session_id(), 0, next);
    zassert_ok(record_put(buf, packet_serialize(&pkt, buf), false, &id));
    zassert_equal(id, next);
    return id;
}

static void pump(k_timeout_t wait)
{
    state_event_e ev;

    for (int i = 0; i < MAX_EVENTS; i++) {
        if (k_msgq_get(&posted, &ev, K_NO_WAIT) == 0) {
            (void)state_ble_process_event(ev, false);
        } else if (tx_dones < sends) {
            tx_dones++;
            (void)state_ble_process_event(STATE_EVENT_TX_DONE, false);
        } else if (k_msgq_get(&posted, &ev, wait) == 0) {
            (void)state_ble_process_event(ev, false);
        } else {
            return;
        }
    }
    zassert_unreachable("more than %d events", MAX_EVENTS);
}

static void connect(void)
{
    zassert_true(state_ble_process_event(STATE_EVENT_CONNECTION_COMPLETE, false));
}

static void reconnect(void)
{
    state_event_e ev;

    zassert_true(state_ble_process_event(STATE_EVENT_LINK_LOST, false));
    zassert_ok(k_msgq_get(&posted, &ev, K_NO_WAIT), "no BLE_IDLE posted");
    zassert_equal(ev, STATE_EVENT_BLE_IDLE, "event %d posted, want BLE_IDLE", ev);
    zassert_true(state_ble_process_event(ev, false));
    connect();
}

static void lose_the_pending_tx_done(void)
{
    tx_dones = sends;
}

static int64_t kick(k_timeout_t wait)
{
    state_event_e ev;
    int64_t at;

    zassert_ok(k_msgq_get(&posted, &ev, wait), "no TX_KICK posted");
    at = k_uptime_get();
    zassert_equal(ev, STATE_EVENT_TX_KICK, "event %d posted, want TX_KICK", ev);
    zassert_true(state_ble_process_event(ev, false));
    return at;
}

static void before(void *f)
{
    zassert_ok(record_init());
    zassert_ok(record_clear());
    record_test_fail_reads(0, 0);
    state_ble_run();
    k_msgq_purge(&posted);
    sends = 0;
    send_err = 0;
    tx_dones = 0;
    atomic_clear(&posts_dropped);
}

static void after(void *f)
{
    zassert_equal(atomic_get(&posts_dropped), 0, "the posted queue was full");
}

static int count_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    (*(int *)param)++;
    return 0;
}

static void after_all(void *f)
{
    char key[16];
    int left = 0;

    zassert_ok(settings_delete(ROOT "/meta"));
    for (int i = 0; i < SLOTS; i++) {
        snprintf(key, sizeof(key), ROOT "/r/%d", i);
        zassert_ok(settings_delete(key));
    }
    zassert_ok(settings_load_subtree_direct(ROOT, count_cb, &left));
    zassert_equal(left, 0);
}
ZTEST_SUITE(uplink, NULL, NULL, before, after, after_all);

int ble_send(const uint8_t *rec, size_t len, uint16_t session_id, uint16_t sequence, size_t *frag)
{
    if (send_err) {
        return send_err;
    }
    if (sends < MAX_SENDS) {
        sent_seq[sends] = sequence;
    }
    sends++;
    return 0;
}

void fsm_post(state_event_e event)
{
    if (k_msgq_put(&posted, &event, K_NO_WAIT) != 0) {
        atomic_inc(&posts_dropped);
    }
}

void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms)
{
}

void fsm_timer_start(fsm_timer_e timer, state_event_e event, uint32_t ms)
{
}

void fsm_timer_stop(fsm_timer_e timer)
{
}

void led_clear(led_prio_e prio)
{
}

void ble_disconnect(void)
{
}

void ble_adv_bonded(void)
{
}

void ble_adv_pairing(void)
{
}

ZTEST(uplink, test_delivers_oldest_first)
{
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    connect();
    pump(K_NO_WAIT);

    zassert_equal(sends, GOOD, "%zu Records sent, want %d", sends, GOOD);
    for (int i = 0; i < GOOD; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(record_unsent(), 0);
}

ZTEST(uplink, test_unsendable_head)
{
    const uint32_t skips = uplink_skip_count();
    uint16_t bad, good[GOOD];

    zassert_ok(record_put(v2_rec, sizeof(v2_rec), false, &bad));
    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    connect();
    pump(K_NO_WAIT);
    for (int i = 0; i < 3; i++) {
        zassert_true(state_ble_process_event(STATE_EVENT_TX_KICK, false));
        pump(K_NO_WAIT);
    }

    zassert_equal(sends, GOOD, "17-byte head Record %u: %zu Records sent", bad, sends);
    for (int i = 0; i < GOOD; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(uplink_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 1);
}

ZTEST(uplink, test_read_error_skipped)
{
    const uint32_t skips = uplink_skip_count();
    int64_t at[READ_ATTEMPTS];
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], UINT32_MAX);
    connect();

    at[0] = kick(K_NO_WAIT);
    zassert_equal(record_test_failed_reads(), 1);
    zassert_true(state_ble_process_event(STATE_EVENT_TX_KICK, false));
    zassert_true(state_ble_process_event(STATE_EVENT_BLE_SUBSCRIBED, false));
    zassert_equal(record_test_failed_reads(), 1);
    for (int i = 1; i < READ_ATTEMPTS; i++) {
        at[i] = kick(K_MSEC(2 * READ_RETRY_MS));
        zassert_equal(record_test_failed_reads(), i + 1);
        zassert_true(at[i] - at[i - 1] >= READ_RETRY_MS, "attempt %d after %lld ms", i + 1,
                     (long long)(at[i] - at[i - 1]));
    }
    pump(K_MSEC(3 * READ_RETRY_MS));

    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS);
    zassert_equal(sends, GOOD - 1, "%zu Records sent, want %d", sends, GOOD - 1);
    for (int i = 0; i < GOOD - 1; i++) {
        zassert_equal(sent_seq[i], good[i + 1], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i + 1]);
    }
    zassert_equal(uplink_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 1);
}

ZTEST(uplink, test_read_error_retried)
{
    const uint32_t skips = uplink_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], READ_ATTEMPTS - 1);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS - 1);
    zassert_equal(sends, GOOD, "%zu Records sent, want %d", sends, GOOD);
    for (int i = 0; i < GOOD; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(uplink_skip_count() - skips, 0);
    zassert_equal(record_unsent(), 0);
}

ZTEST(uplink, test_reconnect_searches_from_oldest)
{
    const uint32_t skips = uplink_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], READ_ATTEMPTS);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));
    zassert_equal(sends, GOOD - 1, "%zu Records sent before the reconnect, want %d", sends,
                  GOOD - 1);
    zassert_equal(uplink_skip_count() - skips, 1);

    reconnect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS);
    zassert_equal(sends, GOOD, "%zu Records sent, want %d", sends, GOOD);
    for (int i = 0; i < GOOD - 1; i++) {
        zassert_equal(sent_seq[i], good[i + 1], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i + 1]);
    }
    zassert_equal(sent_seq[GOOD - 1], good[0], "last send: sequence %u, want %u",
                  sent_seq[GOOD - 1], good[0]);
    zassert_equal(uplink_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 0);
}

ZTEST(uplink, test_reconnect_retries_read_error)
{
    const uint32_t skips = uplink_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[GOOD - 1], UINT32_MAX);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));
    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS);
    zassert_equal(sends, GOOD - 1, "%zu Records sent before the reconnect, want %d", sends,
                  GOOD - 1);
    for (int i = 0; i < GOOD - 1; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(uplink_skip_count() - skips, 1);

    reconnect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    zassert_equal(record_test_failed_reads(), 2 * READ_ATTEMPTS);
    zassert_equal(sends, GOOD - 1, "%zu Records sent, want %d", sends, GOOD - 1);
    zassert_equal(uplink_skip_count() - skips, 2);
    zassert_equal(record_unsent(), 1);
}

ZTEST(uplink, test_link_lost_in_flight_sends_the_record_again)
{
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    connect();
    (void)kick(K_NO_WAIT);
    zassert_equal(sends, 1, "%zu Records sent before the link was lost, want 1", sends);
    lose_the_pending_tx_done();

    reconnect();
    pump(K_NO_WAIT);

    zassert_equal(sends, GOOD + 1, "%zu Records sent, want %d", sends, GOOD + 1);
    zassert_equal(sent_seq[1], good[0], "first send after the reconnect: sequence %u, want %u",
                  sent_seq[1], good[0]);
    for (int i = 1; i < GOOD; i++) {
        zassert_equal(sent_seq[i + 1], good[i], "send %d: sequence %u, want %u", i + 1,
                      sent_seq[i + 1], good[i]);
    }
    zassert_equal(record_unsent(), 0, "%u Records unsent, want 0", record_unsent());
}

ZTEST(uplink, test_sleep_period_holds_until_the_last_record_is_sent)
{
    for (int i = 0; i < GOOD; i++) {
        (void)put_good();
    }
    zassert_false(state_ble_sleep_period_end(), "holds sleep in BLE_IDLE");
    connect();
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the connection");
    pump(K_NO_WAIT);
    zassert_equal(sends, GOOD, "%zu Records sent, want %d", sends, GOOD);
    zassert_false(state_ble_sleep_period_end(), "holds sleep with every Record sent");
}

ZTEST(uplink, test_sleep_period_holds_for_a_record_before_its_kick)
{
    (void)put_good();
    connect();
    pump(K_NO_WAIT);
    zassert_false(state_ble_sleep_period_end(), "holds sleep with every Record sent");

    (void)put_good();
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep for a Record before its kick");
    zassert_true(state_ble_process_event(STATE_EVENT_TX_KICK, false));
    pump(K_NO_WAIT);
    zassert_equal(sends, 2, "%zu Records sent, want 2", sends);
    zassert_false(state_ble_sleep_period_end(), "holds sleep after the new Record was sent");
}

ZTEST(uplink, test_sleep_period_ignores_unsendable_records)
{
    uint16_t bad;

    zassert_ok(record_put(v2_rec, sizeof(v2_rec), false, &bad));
    record_test_fail_reads(put_good(), UINT32_MAX);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    zassert_equal(sends, 0, "%zu Records sent, want 0", sends);
    zassert_equal(record_unsent(), 2);
    zassert_false(state_ble_sleep_period_end(), "holds sleep with only Unsendable Records left");
}

ZTEST(uplink, test_sleep_period_releases_a_stalled_uplink)
{
    for (int i = 0; i < GOOD; i++) {
        (void)put_good();
    }
    connect();
    (void)kick(K_NO_WAIT);
    zassert_equal(sends, 1, "%zu Records sent, want 1", sends);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the connection");

    zassert_false(state_ble_sleep_period_end(), "holds sleep without progress");

    zassert_true(state_ble_process_event(STATE_EVENT_TX_DONE, false));
    zassert_equal(sends, 2, "%zu Records sent, want 2", sends);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after a Record was sent");

    reconnect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after a new connection");
}

ZTEST(uplink, test_sleep_period_ignores_a_failed_mark)
{
    const uint16_t first = put_good();

    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the connection");

    record_test_fail_reads(first, 1);
    zassert_true(state_ble_process_event(STATE_EVENT_TX_DONE, false));
    zassert_equal(sends, 2, "%zu sends, want 2", sends);
    zassert_equal(record_unsent(), 1);
    zassert_false(state_ble_sleep_period_end(), "holds sleep after a failed mark");
}

ZTEST(uplink, test_sleep_period_gives_one_connection_credit_per_wake)
{
    (void)put_good();
    send_err = -EACCES;
    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the first connection");

    reconnect();
    (void)kick(K_NO_WAIT);
    zassert_false(state_ble_sleep_period_end(), "holds sleep for a link that came back");

    state_ble_run();
    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after a new wake");
}

ZTEST(uplink, test_sleep_period_releases_an_unsubscribed_peer)
{
    (void)put_good();

    send_err = -EACCES;
    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the connection");
    zassert_false(state_ble_sleep_period_end(), "holds sleep for a peer that does not subscribe");

    send_err = 0;
    zassert_true(state_ble_process_event(STATE_EVENT_BLE_SUBSCRIBED, false));
    pump(K_NO_WAIT);
    zassert_equal(sends, 1, "%zu Records sent, want 1", sends);
    zassert_equal(record_unsent(), 0);
}
