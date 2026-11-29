#include "storage/record.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#define SLOTS CONFIG_RECORD_SLOTS
#define ROOT  CONFIG_RECORD_SETTINGS_ROOT

/* Holds ROOT "/r/" plus 3 digits (CONFIG_RECORD_SLOTS is at most 512) and the NUL. record.c
 * fails to build when the key does not fit its own buffer, so this size holds the same key. */
#define KEY_LEN (sizeof(ROOT "/r/") + 3)

/**
 * @brief Starts the log, deletes all records, and turns the test faults off before each test.
 *
 * @param[in] f  Test fixture. The function does not use this value.
 */
static void before(void *f)
{
    record_test_fail_meta_writes(0);
    zassert_ok(record_init());
    zassert_ok(record_clear());
    record_inject_fault(false);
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
    char key[KEY_LEN];
    int left = 0;

    zassert_ok(settings_delete(ROOT "/meta"));
    for (int i = 0; i < SLOTS; i++) {
        snprintf(key, sizeof(key), ROOT "/r/%d", i);
        zassert_ok(settings_delete(key));
    }
    zassert_ok(settings_load_subtree_direct(ROOT, count_cb, &left));
    zassert_equal(left, 0);
}
ZTEST_SUITE(record, NULL, NULL, before, NULL, after_all);

/**
 * @brief Adds a 3-byte record to the log.
 *
 * The record bytes are @p tag, @p tag + 1 and @p tag + 2.
 *
 * @param[in] tag   First byte of the record.
 * @param[in] sent  true if the record is already sent.
 *
 * @return ID of the new record.
 */
static uint16_t put_n(uint8_t tag, bool sent)
{
    uint8_t r[3] = { tag, tag + 1, tag + 2 };
    uint16_t id;

    zassert_ok(record_put(r, sizeof(r), sent, &id));
    return id;
}

/**
 * @brief Gives the ID of the oldest record in the log.
 *
 * @return ID of the oldest record. If the log is empty, the result is record_next_id().
 */
static uint16_t log_oldest(void)
{
    return (uint16_t)(record_next_id() - record_count());
}

ZTEST(record, test_roundtrip)
{
    uint8_t in[5] = { 1, 2, 3, 4, 5 }, out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, id2;
    bool sent;

    zassert_ok(record_put(in, 5, true, &id));
    zassert_ok(record_store_peek(0, out, &len, &id2, &sent));
    zassert_equal(len, 5);
    zassert_mem_equal(in, out, 5);
    zassert_equal(id, id2);
    zassert_true(sent);
    zassert_equal(put_n(9, false), (uint16_t)(id + 1));
    zassert_equal(record_count(), 2);
    zassert_equal(record_unsent(), 1);
    zassert_not_equal(record_session_id(), 0);
}

ZTEST(record, test_unsent_order)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, a, b, c;

    zassert_equal(record_next_unsent(log_oldest(), out, &len, &id), -ENOENT);
    a = put_n(10, false);
    b = put_n(20, true);
    c = put_n(30, false);
    zassert_ok(record_next_unsent(log_oldest(), out, &len, &id));
    zassert_equal(id, a);
    zassert_equal(out[0], 10);
    zassert_ok(record_mark_sent(a));
    zassert_ok(record_next_unsent(log_oldest(), out, &len, &id));
    zassert_equal(id, c);
    zassert_ok(record_mark_sent(c));
    zassert_equal(record_next_unsent(log_oldest(), out, &len, &id), -ENOENT);
    zassert_equal(record_mark_sent((uint16_t)(c + 1)), -ENOENT);
    zassert_equal(record_mark_sent((uint16_t)(a - 1)), -ENOENT);
    zassert_equal(record_store_peek(3, out, &len, &id, NULL), -ENOENT);
    zassert_equal(record_unsent(), 0);
    (void)b;
}

ZTEST(record, test_next_unsent_from)
{
    uint8_t out[RECORD_MAX_LEN];
    char key[16];
    size_t len;
    uint16_t id, a, b, c;

    zassert_equal(record_next_unsent(record_next_id(), out, &len, &id), -ENOENT);
    a = put_n(10, false);
    b = put_n(20, true);
    c = put_n(30, false);

    zassert_ok(record_next_unsent(a, out, &len, &id));
    zassert_equal(id, a);
    zassert_equal(out[0], 10);
    // b is marked sent, so the search passes over it.
    zassert_ok(record_next_unsent(b, out, &len, &id));
    zassert_equal(id, c);
    zassert_equal(out[0], 30);
    zassert_equal(record_next_unsent(record_next_id(), out, &len, &id), -ENOENT);
    // The log does not hold a - 1, so the search starts at the oldest record.
    zassert_ok(record_next_unsent((uint16_t)(a - 1), out, &len, &id));
    zassert_equal(id, a);

    // A read error gives the ID, so the caller can search again after it.
    snprintf(key, sizeof(key), ROOT "/r/%u", c % SLOTS);
    zassert_ok(settings_delete(key));
    id = a;
    zassert_equal(record_next_unsent(b, out, &len, &id), -EIO);
    zassert_equal(id, c);
    zassert_equal(record_next_unsent((uint16_t)(id + 1), out, &len, &id), -ENOENT);
}

ZTEST(record, test_next_unsent_id_wrap)
{
    // Same layout as struct meta in record.c: next_id, count, lost, boot.
    const struct {
        uint16_t next_id;
        uint16_t count;
        uint32_t lost;
        uint16_t boot;
    } near_wrap = { 65534, 0, 0, record_session_id() };
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, ids[4];

    zassert_ok(settings_save_one(ROOT "/meta", &near_wrap, sizeof(near_wrap)));
    zassert_ok(settings_load_subtree(ROOT));
    for (int i = 0; i < 4; i++) {
        ids[i] = put_n(i, false);
    }
    zassert_equal(ids[0], 65534);
    zassert_equal(ids[3], 1);

    zassert_ok(record_next_unsent(65535, out, &len, &id));
    zassert_equal(id, 65535);
    zassert_ok(record_mark_sent(65535));
    zassert_ok(record_next_unsent(65535, out, &len, &id));
    zassert_equal(id, 0, "search from 65535 found %u, want 0", id);
    // 65533 is before the oldest record, so the search starts at 65534.
    zassert_ok(record_next_unsent(65533, out, &len, &id));
    zassert_equal(id, 65534);
    zassert_equal(record_next_unsent(2, out, &len, &id), -ENOENT);
}

ZTEST(record, test_next_id)
{
    const uint16_t next = record_next_id();

    zassert_equal(put_n(1, false), next);
    zassert_equal(record_next_id(), (uint16_t)(next + 1));

    record_inject_fault(true);
    zassert_equal(record_put((const uint8_t[]){ 1 }, 1, false, NULL), -EIO);
    zassert_equal(record_next_id(), (uint16_t)(next + 1));
}

ZTEST(record, test_bad_len)
{
    uint8_t r[RECORD_MAX_LEN + 1] = { 0 };

    zassert_equal(record_put(r, 0, false, NULL), -EMSGSIZE);
    zassert_equal(record_put(r, RECORD_MAX_LEN + 1, false, NULL), -EMSGSIZE);
    zassert_ok(record_put(r, RECORD_MAX_LEN, false, NULL));
}

ZTEST(record, test_wraparound)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, ids[SLOTS + 3];

    for (int i = 0; i < SLOTS + 3; i++) {
        ids[i] = put_n(i, false);
    }
    zassert_equal(record_count(), SLOTS);
    zassert_equal(record_lost(), 3);
    // The ring overwrote ids[0], so the search starts at the oldest record.
    zassert_ok(record_next_unsent(ids[0], out, &len, &id));
    zassert_equal(id, ids[3]);
    zassert_ok(record_store_peek(0, out, &len, &id, NULL));
    zassert_equal(id, ids[SLOTS + 2]);
    zassert_equal(out[0], SLOTS + 2);
}

ZTEST(record, test_overwrite_sent)
{
    for (int i = 0; i < SLOTS + 3; i++) {
        put_n(i, true);
    }
    zassert_equal(record_lost(), 0);
    zassert_equal(record_unsent(), 0);
}

ZTEST(record, test_fault)
{
    uint8_t r[2] = { 1, 2 };

    put_n(1, false);
    record_inject_fault(true);
    zassert_equal(record_put(r, 2, false, NULL), -EIO);
    zassert_equal(record_count(), 1);
    zassert_equal(record_lost(), 0);
    record_inject_fault(false);
    zassert_ok(record_put(r, 2, false, NULL));
    zassert_equal(record_count(), 2);
}

ZTEST(record, test_meta_write_fault)
{
    const uint8_t fresh[3] = { 0xA0, 0xA1, 0xA2 };
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t oldest, next, id;
    uint32_t lost;

    // A full log of unsent records. The slot of the next ID holds the oldest record.
    for (int i = 0; i < SLOTS; i++) {
        put_n(i, false);
    }
    oldest = log_oldest();
    next = record_next_id();
    lost = record_lost();

    // The slot write goes to flash, and the metadata write after it fails.
    record_test_fail_meta_writes(1);
    zassert_equal(record_put(fresh, sizeof(fresh), false, NULL), -EIO);

    // The oldest ID now serves the new bytes, and the lost count does not change.
    zassert_ok(record_store_peek(SLOTS - 1, out, &len, &id, NULL));
    zassert_equal(id, oldest);
    zassert_equal(len, sizeof(fresh));
    zassert_mem_equal(out, fresh, sizeof(fresh));
    zassert_equal(record_lost(), lost);
    zassert_equal(record_count(), SLOTS);

    // The Uplink read path gives the new bytes too, so they can reach the laptop.
    zassert_ok(record_next_unsent(oldest, out, &len, &id));
    zassert_equal(id, oldest);
    zassert_mem_equal(out, fresh, sizeof(fresh));

    // The ID is not used up: the next record gets it again.
    zassert_equal(record_next_id(), next);
    zassert_equal(put_n(0xB0, false), next);
    // That put counts the loss from the RAM sent flag of the replaced record (unsent here).
    zassert_equal(record_lost(), lost + 1);
}

ZTEST(record, test_meta_write_fault_not_full)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t next;

    put_n(10, false);
    next = record_next_id();

    record_test_fail_meta_writes(1);
    zassert_equal(record_put((const uint8_t[]){ 0xA0 }, 1, false, NULL), -EIO);

    // No ID serves the new bytes: the log still holds only the first record.
    zassert_equal(record_count(), 1);
    zassert_ok(record_store_peek(0, out, &len, NULL, NULL));
    zassert_equal(out[0], 10);
    zassert_equal(record_store_peek(1, out, &len, NULL, NULL), -ENOENT);
    zassert_equal(record_next_id(), next);
}

ZTEST(record, test_reload)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, last = 0;
    bool sent;

    for (int i = 0; i < SLOTS + 2; i++) {
        last = put_n(i, i % 2);
    }
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_count(), SLOTS);
    zassert_equal(record_lost(), 1);
    zassert_ok(record_store_peek(0, out, &len, &id, &sent));
    zassert_equal(id, last);
    zassert_equal(out[0], SLOTS + 1);
    zassert_equal(sent, (SLOTS + 1) % 2);
    zassert_equal(record_unsent(), SLOTS / 2);
}

ZTEST(record, test_missing_slot)
{
    uint8_t out[RECORD_MAX_LEN];
    char key[KEY_LEN];
    size_t len;
    uint16_t id;

    put_n(1, false);
    id = put_n(2, false);
    snprintf(key, sizeof(key), ROOT "/r/%u", id % SLOTS);
    zassert_ok(settings_delete(key));
    zassert_equal(record_store_peek(0, out, &len, NULL, NULL), -EIO);
    zassert_equal(record_mark_sent(id), -EIO);
    zassert_ok(record_store_peek(1, out, &len, NULL, NULL));
    zassert_equal(len, 3);
}

ZTEST(record, test_short_slot)
{
    // The header says 17 record bytes, but the value holds only the 2-byte header.
    const uint8_t hdr[2] = { 0, 17 };
    uint8_t out[RECORD_MAX_LEN];
    char key[KEY_LEN];
    size_t len;
    uint16_t id;

    id = put_n(1, false);
    snprintf(key, sizeof(key), ROOT "/r/%u", id % SLOTS);
    zassert_ok(settings_save_one(key, hdr, sizeof(hdr)));
    zassert_equal(record_store_peek(0, out, &len, NULL, NULL), -EIO);
    zassert_equal(record_mark_sent(id), -EIO);
}
