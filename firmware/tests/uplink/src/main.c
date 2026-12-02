#include "ble/ble_service.h"
#include "ble/packet.h"
#include "fsm/state_ble.h"
#include "fsm/state_machine.h"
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
#define READ_RETRY_MS 100  // Ticket #18: read attempts are 100 ms apart.
#define READ_ATTEMPTS 3    // Ticket #18: 3 read attempts in total, then a skip.

LOG_MODULE_REGISTER(fsm, LOG_LEVEL_INF);

/*
 * A packet v2 Record (17 bytes), copied from the development kit's Log (`hs store list`, id 17).
 * packet_parse() rejects it, because PACKET_SIZE is 18 bytes since packet v3.
 */
static const uint8_t v2_rec[] = { 0x02, 0x0f, 0x00, 0x18, 0x00, 0x00, 0x00, 0x11, 0x00,
                                  0x5a, 0x09, 0x00, 0x80, 0xc4, 0x0b, 0xa3, 0xc0 };

static uint16_t sent_seq[MAX_SENDS];
static size_t sends;
static int send_err;  // ble_send() returns this value. 0 unless a test sets it.
static size_t tx_dones;
static size_t led_requests;
static size_t timer_starts;
static atomic_t posts_dropped;
K_MSGQ_DEFINE(posted, sizeof(state_event_e), 16, 4);

/**
 * @brief Adds a good Record (a packet that parses) to the Log.
 *
 * The packet sequence is the ID that the Record gets.
 *
 * @return ID of the new Record.
 */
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

/**
 * @brief Gives the BLE region every event it posted, and a TX_DONE after each new send.
 *
 * The function plays the part of the main loop and of the BLE stack. It stops when no event is
 * posted within @p wait and no send is waiting for its TX_DONE.
 *
 * @param[in] wait  Time to wait for a posted event, for example a retry that tx_retry posts.
 */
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

/**
 * @brief Connects the BLE region. Entering CONNECTED posts the first TX_KICK.
 */
static void connect(void)
{
    zassert_true(state_ble_process_event(STATE_EVENT_CONNECTION_COMPLETE, false));
}

/**
 * @brief Drops the link and connects the BLE region again.
 *
 * LINK_LOST enters DISCONNECTED, which posts BLE_IDLE. The function gives that BLE_IDLE to the
 * BLE region, then connects. Call it only when no other event is posted.
 */
static void reconnect(void)
{
    state_event_e ev;

    zassert_true(state_ble_process_event(STATE_EVENT_LINK_LOST, false));
    zassert_ok(k_msgq_get(&posted, &ev, K_NO_WAIT), "no BLE_IDLE posted");
    zassert_equal(ev, STATE_EVENT_BLE_IDLE, "event %d posted, want BLE_IDLE", ev);
    zassert_true(state_ble_process_event(ev, false));
    connect();
}

/**
 * @brief Waits for one posted TX_KICK and gives it to the BLE region.
 *
 * @param[in] wait  Time to wait for the TX_KICK.
 *
 * @return Uptime in ms when the TX_KICK arrived.
 */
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

/**
 * @brief Empties the Log and puts the BLE region back in BLE_IDLE before each test.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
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

/**
 * @brief Checks that every event the code under test posted fit in the queue.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
static void after(void *f)
{
    zassert_equal(atomic_get(&posts_dropped), 0, "the posted queue was full");
}

/**
 * @brief Counts one saved key during settings_load_subtree_direct().
 *
 * @param[in]  key      Key name. The function does not use this value.
 * @param[in]  len      Size of the saved value. The function does not use this value.
 * @param[in]  read_cb  Reader of the saved value. The function does not use this value.
 * @param[in]  arg      Value for @p read_cb. The function does not use this value.
 * @param[out] param    Receives the count. Points to an int.
 *
 * @retval 0  Always.
 */
static int count_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    (*(int *)param)++;
    return 0;
}

/**
 * @brief Deletes every key under the test settings root and checks that none stay.
 *
 * The suite writes under its own root, so a run on the board does not change the app's log.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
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

/*
 * Test hook in state_ble.c. It has no declaration in state_ble.h, because ticket #18 keeps that
 * header out of scope.
 */
extern uint32_t state_ble_skip_count(void);

/**
 * @brief Recorder for the BLE stack. It keeps the sequence of each packet and queues nothing.
 *
 * A failed send is not recorded, so pump() gives a TX_DONE only for a packet that was queued.
 *
 * @return send_err. 0 is as if every fragment were queued.
 */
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

/**
 * @brief Recorder for the state machine queue. pump() reads the events back.
 *
 * tx_retry calls this function from the system work queue, so it only puts the event in a
 * message queue.
 */
void fsm_post(state_event_e event)
{
    if (k_msgq_put(&posted, &event, K_NO_WAIT) != 0) {
        atomic_inc(&posts_dropped);
    }
}

/**
 * @brief Recorder for the LED. It counts the calls.
 */
void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms)
{
    led_requests++;
}

/**
 * @brief Recorder for the state machine timers. It counts the calls.
 */
void fsm_timer_start(fsm_timer_e timer, state_event_e event, uint32_t ms)
{
    timer_starts++;
}

/**
 * @brief Stand-ins for calls that the Uplink does not depend on. They do nothing.
 */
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
    const uint32_t skips = state_ble_skip_count();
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

    // The Uplink skips the 17-byte head Record once and delivers every good Record behind it.
    zassert_equal(sends, GOOD, "17-byte head Record %u: %zu Records sent", bad, sends);
    for (int i = 0; i < GOOD; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(state_ble_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 1);
}

ZTEST(uplink, test_read_error_skipped)
{
    const uint32_t skips = state_ble_skip_count();
    int64_t at[READ_ATTEMPTS];
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], UINT32_MAX);
    connect();

    at[0] = kick(K_NO_WAIT);
    zassert_equal(record_test_failed_reads(), 1);
    // A kick from another source does not read again while the retry waits.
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

    // After 3 failed reads, the Uplink skips the Record and delivers the next ones.
    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS);
    zassert_equal(sends, GOOD - 1, "%zu Records sent, want %d", sends, GOOD - 1);
    for (int i = 0; i < GOOD - 1; i++) {
        zassert_equal(sent_seq[i], good[i + 1], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i + 1]);
    }
    zassert_equal(state_ble_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 1);
}

ZTEST(uplink, test_read_error_retried)
{
    const uint32_t skips = state_ble_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], READ_ATTEMPTS - 1);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    // The third read succeeds, so the Record is delivered and nothing is skipped.
    zassert_equal(record_test_failed_reads(), READ_ATTEMPTS - 1);
    zassert_equal(sends, GOOD, "%zu Records sent, want %d", sends, GOOD);
    for (int i = 0; i < GOOD; i++) {
        zassert_equal(sent_seq[i], good[i], "send %d: sequence %u, want %u", i, sent_seq[i],
                      good[i]);
    }
    zassert_equal(state_ble_skip_count() - skips, 0);
    zassert_equal(record_unsent(), 0);
}

ZTEST(uplink, test_reconnect_searches_from_oldest)
{
    const uint32_t skips = state_ble_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    record_test_fail_reads(good[0], READ_ATTEMPTS);
    connect();
    pump(K_MSEC(2 * READ_RETRY_MS));
    zassert_equal(sends, GOOD - 1, "%zu Records sent before the reconnect, want %d", sends,
                  GOOD - 1);
    zassert_equal(state_ble_skip_count() - skips, 1);

    // The fault is used up. After a new connection the search starts at the oldest unsent Record
    // again, so the skipped Record is read and delivered.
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
    zassert_equal(state_ble_skip_count() - skips, 1);
    zassert_equal(record_unsent(), 0);
}

ZTEST(uplink, test_reconnect_retries_read_error)
{
    const uint32_t skips = state_ble_skip_count();
    uint16_t good[GOOD];

    for (int i = 0; i < GOOD; i++) {
        good[i] = put_good();
    }
    // The newest Record fails, so no successful read sets the attempt count to 0 between its skip
    // and its next read after the reconnect.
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
    zassert_equal(state_ble_skip_count() - skips, 1);

    // The fault stays on. The skip did not use up the attempts of the next connection: the Record
    // gets READ_ATTEMPTS more reads, and then it is skipped again.
    reconnect();
    pump(K_MSEC(2 * READ_RETRY_MS));

    zassert_equal(record_test_failed_reads(), 2 * READ_ATTEMPTS);
    zassert_equal(sends, GOOD - 1, "%zu Records sent, want %d", sends, GOOD - 1);
    zassert_equal(state_ble_skip_count() - skips, 2);
    zassert_equal(record_unsent(), 1);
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

    // A measurement stores a Record. A SLEEP_GUARD can come before the TX_KICK of the Record.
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

    // The Uplink stepped past both Records, so they stay unsent and do not hold sleep.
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

    // No TX_DONE came since the last check, so the Uplink made no progress.
    zassert_false(state_ble_sleep_period_end(), "holds sleep without progress");

    // The TX_DONE marks the Record sent, which is progress, and the next Record goes out.
    zassert_true(state_ble_process_event(STATE_EVENT_TX_DONE, false));
    zassert_equal(sends, 2, "%zu Records sent, want 2", sends);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after a Record was sent");

    // The delivery gave the connection credit back, so a new connection is progress.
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

    // The mark of the Record fails, so the TX_DONE is no progress, and the Record goes out again.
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

    // The link drops and comes back with no delivery, so the new connection is no progress.
    reconnect();
    (void)kick(K_NO_WAIT);
    zassert_false(state_ble_sleep_period_end(), "holds sleep for a link that came back");

    // A new wake gives the credit back.
    state_ble_run();
    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after a new wake");
}

ZTEST(uplink, test_sleep_period_releases_an_unsubscribed_peer)
{
    (void)put_good();

    // ble_send() returns -EACCES while the peer is not subscribed.
    send_err = -EACCES;
    connect();
    (void)kick(K_NO_WAIT);
    zassert_true(state_ble_sleep_period_end(), "does not hold sleep after the connection");
    zassert_false(state_ble_sleep_period_end(), "holds sleep for a peer that does not subscribe");

    // The peer subscribes late. The Record still goes out.
    send_err = 0;
    zassert_true(state_ble_process_event(STATE_EVENT_BLE_SUBSCRIBED, false));
    pump(K_NO_WAIT);
    zassert_equal(sends, 1, "%zu Records sent, want 1", sends);
    zassert_equal(record_unsent(), 0);
}
