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

#define SLOTS      CONFIG_RECORD_SLOTS
#define ROOT       CONFIG_RECORD_SETTINGS_ROOT
#define MAX_SENDS  16
#define MAX_EVENTS 64
#define GOOD       3

LOG_MODULE_REGISTER(fsm, LOG_LEVEL_INF);

/*
 * A packet v2 Record (17 bytes), copied from the development kit's Log (`hs store list`, id 17).
 * packet_parse() rejects it, because PACKET_SIZE is 18 bytes since packet v3.
 */
static const uint8_t v2_rec[] = { 0x02, 0x0f, 0x00, 0x18, 0x00, 0x00, 0x00, 0x11, 0x00,
                                  0x5a, 0x09, 0x00, 0x80, 0xc4, 0x0b, 0xa3, 0xc0 };

static uint16_t sent_seq[MAX_SENDS];
static size_t sends;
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
    size_t done = sends;
    state_event_e ev;

    for (int i = 0; i < MAX_EVENTS; i++) {
        if (k_msgq_get(&posted, &ev, K_NO_WAIT) == 0) {
            (void)state_ble_process_event(ev, false);
        } else if (done < sends) {
            done++;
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
 * @brief Empties the Log and puts the BLE region back in BLE_IDLE before each test.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
static void before(void *f)
{
    zassert_ok(record_init());
    zassert_ok(record_clear());
    state_ble_run();
    k_msgq_purge(&posted);
    sends = 0;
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

/**
 * @brief Recorder for the BLE stack. It keeps the sequence of each packet and queues nothing.
 *
 * @return 0, as if every fragment were queued.
 */
int ble_send(const uint8_t *rec, size_t len, uint16_t session_id, uint16_t sequence, size_t *frag)
{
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
    uint16_t bad;

    zassert_ok(record_put(v2_rec, sizeof(v2_rec), false, &bad));
    for (int i = 0; i < GOOD; i++) {
        put_good();
    }
    connect();
    pump(K_NO_WAIT);
    for (int i = 0; i < 3; i++) {
        zassert_true(state_ble_process_event(STATE_EVENT_TX_KICK, false));
        pump(K_NO_WAIT);
    }

    // The Uplink returns the 17-byte head Record on every kick, fails to parse it, sends nothing.
    zassert_equal(sends, 0, "17-byte head Record %u: %zu Records sent", bad, sends);
    zassert_equal(record_unsent(), 1 + GOOD);
}
