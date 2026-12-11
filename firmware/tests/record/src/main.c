#include "storage/record.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#define SLOTS CONFIG_RECORD_SLOTS
#define ROOT  CONFIG_RECORD_SETTINGS_ROOT

#define KEY_LEN (sizeof(ROOT "/r/") + 3)

#define META_LEN       12
#define SHORT_META_LEN 10
#define HDR_LEN        2

static void before(void *f)
{
    record_test_fail_meta_writes(0);
    zassert_ok(record_init());
    zassert_ok(record_clear());
    record_inject_fault(false);
}

static int count_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    (*(int *)param)++;
    return 0;
}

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
    zassert_equal(left, 0, "%d settings keys left after the suite, want 0", left);
}
ZTEST_SUITE(record, NULL, NULL, before, NULL, after_all);

static uint16_t put_n(uint8_t tag, bool sent)
{
    uint8_t r[3] = { tag, tag + 1, tag + 2 };
    uint16_t id;
    int err;

    err = record_put(r, sizeof(r), sent, &id);
    zassert_ok(err, "put of Record %u returned %d", tag, err);
    return id;
}

static void delete_slot_of(uint16_t id)
{
    char key[KEY_LEN];

    snprintf(key, sizeof(key), ROOT "/r/%u", id % SLOTS);
    zassert_ok(settings_delete(key), "delete of the slot of Record %u failed", id);
}

ZTEST(record, test_roundtrip)
{
    uint8_t in[5] = { 1, 2, 3, 4, 5 }, out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, id2;
    bool sent;

    zassert_ok(record_put(in, 5, true, &id), "put of a 5-byte Record failed");
    zassert_ok(record_peek(0, out, &len, &id2, &sent), "peek of the newest Record failed");
    zassert_equal(len, 5, "peek returned %zu bytes, want 5", len);
    zassert_mem_equal(in, out, 5, "peek returned other bytes than were put");
    zassert_equal(id, id2, "peek returned ID %u, put returned %u", id2, id);
    zassert_true(sent, "a Record put as sent peeks as unsent");
    zassert_equal(put_n(9, false), (uint16_t)(id + 1), "the next put did not get ID %u", id + 1);
    zassert_equal(record_count(), 2, "count %u after 2 puts, want 2", record_count());
    zassert_equal(record_unsent_count(), 1, "unsent %u after 1 unsent put, want 1",
                  record_unsent_count());
    zassert_not_equal(record_session_id(), 0, "session ID 0 after record_init");
}

ZTEST(record, test_unsent_order)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, a, c;

    zassert_equal(record_next_unsent(record_oldest_id(), out, &len, &id), -ENOENT,
                  "an empty Log found an unsent Record");
    a = put_n(10, false);
    (void)put_n(20, true);
    c = put_n(30, false);
    zassert_ok(record_next_unsent(record_oldest_id(), out, &len, &id), "no unsent Record found");
    zassert_equal(id, a, "first unsent ID %u, want %u", id, a);
    zassert_equal(out[0], 10, "first unsent tag %u, want 10", out[0]);
    zassert_ok(record_mark_sent(a), "mark of Record %u failed", a);
    zassert_ok(record_next_unsent(record_oldest_id(), out, &len, &id), "no unsent Record found");
    zassert_equal(id, c, "unsent ID %u after marking %u, want %u", id, a, c);
    zassert_ok(record_mark_sent(c), "mark of Record %u failed", c);
    zassert_equal(record_next_unsent(record_oldest_id(), out, &len, &id), -ENOENT,
                  "an unsent Record found after all were marked");
    zassert_equal(record_mark_sent((uint16_t)(c + 1)), -ENOENT, "mark of a future ID succeeded");
    zassert_equal(record_mark_sent((uint16_t)(a - 1)), -ENOENT, "mark of an older ID succeeded");
    zassert_equal(record_peek(3, out, &len, &id, NULL), -ENOENT,
                  "peek past the oldest Record succeeded");
    zassert_equal(record_unsent_count(), 0, "unsent %u after all were marked, want 0",
                  record_unsent_count());
}

ZTEST(record, test_next_unsent_from)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, a, b, c;

    zassert_equal(record_next_unsent(record_next_id(), out, &len, &id), -ENOENT,
                  "an empty Log found an unsent Record");
    a = put_n(10, false);
    b = put_n(20, true);
    c = put_n(30, false);

    zassert_ok(record_next_unsent(a, out, &len, &id), "search from %u failed", a);
    zassert_equal(id, a, "search from %u found %u, want %u", a, id, a);
    zassert_equal(out[0], 10, "search from %u read tag %u, want 10", a, out[0]);
    zassert_ok(record_next_unsent(b, out, &len, &id), "search from sent %u failed", b);
    zassert_equal(id, c, "search from sent %u found %u, want %u", b, id, c);
    zassert_equal(out[0], 30, "search from %u read tag %u, want 30", b, out[0]);
    zassert_equal(record_next_unsent(record_next_id(), out, &len, &id), -ENOENT,
                  "search from the next ID found a Record");
    zassert_ok(record_next_unsent((uint16_t)(a - 1), out, &len, &id),
               "search from before the oldest failed");
    zassert_equal(id, a, "search from before the oldest found %u, want %u", id, a);
}

ZTEST(record, test_next_unsent_id_wrap)
{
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
    zassert_equal(ids[0], 65534, "first ID %u, want 65534", ids[0]);
    zassert_equal(ids[3], 1, "fourth ID %u, want 1 after the wrap", ids[3]);

    zassert_ok(record_next_unsent(65535, out, &len, &id), "search from 65535 failed");
    zassert_equal(id, 65535, "search from 65535 found %u, want 65535", id);
    zassert_ok(record_mark_sent(65535), "mark of 65535 failed");
    zassert_ok(record_next_unsent(65535, out, &len, &id), "search from sent 65535 failed");
    zassert_equal(id, 0, "search from 65535 found %u, want 0", id);
    zassert_ok(record_next_unsent(65533, out, &len, &id), "search from 65533 failed");
    zassert_equal(id, 65534, "search from 65533 found %u, want 65534", id);
    zassert_equal(record_next_unsent(2, out, &len, &id), -ENOENT,
                  "search from the next ID 2 found a Record");
}

ZTEST(record, test_bad_len)
{
    uint8_t r[RECORD_MAX_LEN + 1] = { 0 };

    zassert_equal(record_put(r, 0, false, NULL), -EMSGSIZE, "put of 0 bytes was accepted");
    zassert_equal(record_put(r, RECORD_MAX_LEN + 1, false, NULL), -EMSGSIZE,
                  "put of %d bytes was accepted", RECORD_MAX_LEN + 1);
    zassert_ok(record_put(r, RECORD_MAX_LEN, false, NULL), "put of %d bytes failed",
               RECORD_MAX_LEN);
}

ZTEST(record, test_wraparound)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, ids[SLOTS + 3];

    for (int i = 0; i < SLOTS + 3; i++) {
        ids[i] = put_n(i, false);
    }
    zassert_equal(record_count(), SLOTS, "count %u after %d puts, want %d", record_count(),
                  SLOTS + 3, SLOTS);
    zassert_equal(record_lost_count(), 3, "lost %u after 3 unsent overwrites, want 3",
                  record_lost_count());
    zassert_ok(record_next_unsent(ids[0], out, &len, &id), "search from the lost %u failed",
               ids[0]);
    zassert_equal(id, ids[3], "search from the lost %u found %u, want %u", ids[0], id, ids[3]);
    zassert_ok(record_peek(0, out, &len, &id, NULL), "peek of the newest Record failed");
    zassert_equal(id, ids[SLOTS + 2], "newest ID %u, want %u", id, ids[SLOTS + 2]);
    zassert_equal(out[0], SLOTS + 2, "newest tag %u, want %d", out[0], SLOTS + 2);
}

ZTEST(record, test_overwrite_sent)
{
    for (int i = 0; i < SLOTS + 3; i++) {
        put_n(i, true);
    }
    zassert_equal(record_count(), SLOTS, "count %u after %d sent puts, want %d", record_count(),
                  SLOTS + 3, SLOTS);
    zassert_equal(record_lost_count(), 0, "lost %u after sent overwrites, want 0",
                  record_lost_count());
    zassert_equal(record_unsent_count(), 0, "unsent %u after sent puts, want 0",
                  record_unsent_count());
}

ZTEST(record, test_fault)
{
    uint8_t r[2] = { 1, 2 };
    uint16_t next;

    put_n(1, false);
    next = record_next_id();
    record_inject_fault(true);
    zassert_equal(record_put(r, 2, false, NULL), -EIO, "put with the fault set did not fail");
    zassert_equal(record_count(), 1, "count %u after a failed put, want 1", record_count());
    zassert_equal(record_lost_count(), 0, "lost %u after a failed put, want 0",
                  record_lost_count());
    zassert_equal(record_next_id(), next, "next ID %u after a failed put, want %u",
                  record_next_id(), next);
    record_inject_fault(false);
    zassert_ok(record_put(r, 2, false, NULL), "put after the fault cleared failed");
    zassert_equal(record_count(), 2, "count %u after the next put, want 2", record_count());
}

ZTEST(record, test_meta_write_fault)
{
    const uint8_t fresh[3] = { 0xA0, 0xA1, 0xA2 };
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t oldest, next, id;
    uint32_t lost;

    for (int i = 0; i < SLOTS; i++) {
        put_n(i, false);
    }
    oldest = record_oldest_id();
    next = record_next_id();
    lost = record_lost_count();

    record_test_fail_meta_writes(1);
    zassert_equal(record_put(fresh, sizeof(fresh), false, NULL), -EIO,
                  "put with a failed meta write did not fail");

    zassert_ok(record_peek(SLOTS - 1, out, &len, &id, NULL), "peek of the oldest failed");
    zassert_equal(id, oldest, "oldest ID %u, want %u", id, oldest);
    zassert_equal(len, sizeof(fresh), "oldest is %zu bytes, want %zu", len, sizeof(fresh));
    zassert_mem_equal(out, fresh, sizeof(fresh), "the oldest slot does not hold the new bytes");
    zassert_equal(record_lost_count(), lost, "lost %u, want %u", record_lost_count(), lost);
    zassert_equal(record_count(), SLOTS, "count %u, want %d", record_count(), SLOTS);

    zassert_ok(record_next_unsent(oldest, out, &len, &id), "search from %u failed", oldest);
    zassert_equal(id, oldest, "search from %u found %u, want %u", oldest, id, oldest);
    zassert_mem_equal(out, fresh, sizeof(fresh), "search read other bytes than the slot holds");

    zassert_equal(record_next_id(), next, "next ID %u, want %u", record_next_id(), next);
    zassert_equal(put_n(0xB0, false), next, "the next put did not reuse ID %u", next);
    zassert_equal(record_lost_count(), lost + 1, "lost %u after the next put, want %u",
                  record_lost_count(), lost + 1);
}

ZTEST(record, test_meta_write_fault_not_full)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t next;

    put_n(10, false);
    next = record_next_id();

    record_test_fail_meta_writes(1);
    zassert_equal(record_put((const uint8_t[]){ 0xA0 }, 1, false, NULL), -EIO,
                  "put with a failed meta write did not fail");

    zassert_equal(record_count(), 1, "count %u, want 1", record_count());
    zassert_ok(record_peek(0, out, &len, NULL, NULL), "peek of the newest failed");
    zassert_equal(out[0], 10, "newest tag %u, want 10", out[0]);
    zassert_equal(record_peek(1, out, &len, NULL, NULL), -ENOENT,
                  "the failed put is visible to peek");
    zassert_equal(record_next_id(), next, "next ID %u, want %u", record_next_id(), next);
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
    zassert_equal(record_count(), SLOTS, "count %u after reload, want %d", record_count(), SLOTS);
    zassert_equal(record_lost_count(), 1, "lost %u after reload, want 1", record_lost_count());
    zassert_equal(record_next_id(), (uint16_t)(last + 1), "next ID %u after reload, want %u",
                  record_next_id(), last + 1);
    zassert_ok(record_peek(0, out, &len, &id, &sent), "peek of the newest failed");
    zassert_equal(id, last, "newest ID %u after reload, want %u", id, last);
    zassert_equal(out[0], SLOTS + 1, "newest tag %u, want %d", out[0], SLOTS + 1);
    zassert_equal(sent, (SLOTS + 1) % 2, "newest sent %d, want %d", sent, (SLOTS + 1) % 2);
    zassert_equal(record_unsent_count(), SLOTS / 2, "unsent %u after reload, want %d",
                  record_unsent_count(), SLOTS / 2);
}

ZTEST(record, test_clear_keeps_the_next_id)
{
    uint16_t next;

    put_n(1, false);
    put_n(2, false);
    next = record_next_id();
    zassert_ok(record_clear(), "clear failed");
    zassert_equal(record_count(), 0, "count %u after clear, want 0", record_count());
    zassert_equal(record_unsent_count(), 0, "unsent %u after clear, want 0", record_unsent_count());
    zassert_equal(record_lost_count(), 0, "lost %u after clear, want 0", record_lost_count());
    zassert_equal(record_next_id(), next, "next ID %u after clear, want %u", record_next_id(),
                  next);
    zassert_equal(put_n(3, false), next, "the first put after clear did not get ID %u", next);
}

ZTEST(record, test_missing_slot)
{
    uint8_t out[RECORD_MAX_LEN];
    size_t len;
    uint16_t id, older, missing, newer;

    older = put_n(1, false);
    missing = put_n(2, false);
    newer = put_n(3, false);
    delete_slot_of(missing);
    zassert_equal(record_peek(1, out, &len, NULL, NULL), -EIO,
                  "peek of the missing Record %u did not fail", missing);
    zassert_equal(record_mark_sent(missing), -EIO, "mark of the missing Record %u did not fail",
                  missing);
    zassert_ok(record_peek(2, out, &len, NULL, NULL), "peek of Record %u failed", older);
    zassert_equal(len, 3, "Record %u is %zu bytes, want 3", older, len);

    id = older;
    zassert_ok(record_mark_sent(older), "mark of Record %u failed", older);
    zassert_equal(record_next_unsent(older, out, &len, &id), -EIO,
                  "search over the missing Record %u did not fail", missing);
    zassert_equal(id, missing, "the failed search reported ID %u, want %u", id, missing);
    zassert_ok(record_next_unsent((uint16_t)(id + 1), out, &len, &id),
               "search past the missing Record failed");
    zassert_equal(id, newer, "search past the missing Record found %u, want %u", id, newer);
}

ZTEST(record, test_short_slot)
{
    const uint8_t hdr[2] = { 0, 17 };
    uint8_t out[RECORD_MAX_LEN];
    char key[KEY_LEN];
    size_t len;
    uint16_t id;

    id = put_n(1, false);
    snprintf(key, sizeof(key), ROOT "/r/%u", id % SLOTS);
    zassert_ok(settings_save_one(key, hdr, sizeof(hdr)));
    zassert_equal(record_peek(0, out, &len, NULL, NULL), -EIO,
                  "peek of a 2-byte slot did not fail");
    zassert_equal(record_mark_sent(id), -EIO, "mark of a 2-byte slot did not fail");
}

ZTEST(record, test_meta_bytes)
{
    uint8_t meta[META_LEN + 1];

    (void)put_n(1, false);
    (void)put_n(2, true);
    zassert_equal(settings_load_one(ROOT "/meta", meta, sizeof(meta)), META_LEN,
                  "the stored meta is not %d bytes", META_LEN);
    zassert_equal(sys_get_le16(&meta[0]), record_next_id(), "meta next ID %u, want %u",
                  sys_get_le16(&meta[0]), record_next_id());
    zassert_equal(sys_get_le16(&meta[2]), record_count(), "meta count %u, want %u",
                  sys_get_le16(&meta[2]), record_count());
    zassert_equal(sys_get_le32(&meta[4]), record_lost_count(), "meta lost %u, want %u",
                  sys_get_le32(&meta[4]), record_lost_count());
    zassert_equal(sys_get_le16(&meta[8]), record_session_id(), "meta boot %u, want %u",
                  sys_get_le16(&meta[8]), record_session_id());
    zassert_equal(sys_get_le16(&meta[10]), SLOTS, "meta slot count %u, want %d",
                  sys_get_le16(&meta[10]), SLOTS);
}

ZTEST(record, test_meta_of_another_length)
{
    uint8_t meta[SHORT_META_LEN] = { 0 };
    uint16_t next_id;

    (void)put_n(1, false);
    next_id = record_next_id();
    sys_put_le16(500, &meta[0]);
    sys_put_le16(0, &meta[2]);
    sys_put_le16(record_session_id(), &meta[8]);
    zassert_ok(settings_save_one(ROOT "/meta", meta, sizeof(meta)));
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_next_id(), next_id, "next ID %u after a %d-byte meta, want %u as before",
                  record_next_id(), SHORT_META_LEN, next_id);
}

ZTEST(record, test_meta_count_above_the_log_size)
{
    uint8_t meta[META_LEN] = { 0 };

    sys_put_le16(3 * SLOTS, &meta[0]);
    sys_put_le16(2 * SLOTS, &meta[2]);
    sys_put_le16(record_session_id(), &meta[8]);
    zassert_ok(settings_save_one(ROOT "/meta", meta, sizeof(meta)));
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_count(), SLOTS, "count %u after a meta count of %d, want the Log size %d",
                  record_count(), 2 * SLOTS, SLOTS);
    zassert_equal(record_next_id(), 3 * SLOTS, "next ID %u, want %d", record_next_id(), 3 * SLOTS);
}

static void save_slot(uint16_t slot, bool sent)
{
    const uint8_t bytes[HDR_LEN + 3] = { sent, 3, 7, 8, 9 };
    char key[KEY_LEN];

    snprintf(key, sizeof(key), ROOT "/r/%u", slot);
    zassert_ok(settings_save_one(key, bytes, sizeof(bytes)), "save of slot %u failed", slot);
}

static void save_meta(uint16_t next_id, uint16_t count, uint16_t slots)
{
    uint8_t meta[META_LEN] = { 0 };

    sys_put_le16(next_id, &meta[0]);
    sys_put_le16(count, &meta[2]);
    sys_put_le32(record_lost_count(), &meta[4]);
    sys_put_le16(record_session_id(), &meta[8]);
    sys_put_le16(slots, &meta[10]);
    zassert_ok(settings_save_one(ROOT "/meta", meta, sizeof(meta)));
}

ZTEST(record, test_log_of_another_size_is_dropped)
{
    const uint16_t next_id = 5 * SLOTS;
    char key[KEY_LEN];
    uint8_t slot[HDR_LEN + 3];

    save_slot(0, false);
    save_slot(1, true);
    save_slot(SLOTS, false);
    save_meta(next_id, 3, 2 * SLOTS);
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_count(), 0, "count %u after a Log of %d slots, want 0", record_count(),
                  2 * SLOTS);
    zassert_equal(record_unsent_count(), 0, "unsent %u after a Log of %d slots, want 0",
                  record_unsent_count(), 2 * SLOTS);
    zassert_equal(record_lost_count(), 2, "lost %u after dropping 2 unsent Records, want 2",
                  record_lost_count());
    zassert_equal(record_next_id(), next_id, "next ID %u after a Log of %d slots, want %u",
                  record_next_id(), 2 * SLOTS, next_id);
    zassert_equal(put_n(1, false), next_id, "the first put after the drop did not get ID %u",
                  next_id);

    zassert_ok(record_clear());
    snprintf(key, sizeof(key), ROOT "/r/%d", SLOTS);
    zassert_true(settings_load_one(key, slot, sizeof(slot)) <= 0,
                 "clear left slot %d of the larger Log in flash", SLOTS);
}

ZTEST(record, test_log_of_the_same_size_is_kept)
{
    save_slot(0, false);
    save_meta(1, 1, SLOTS);
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_count(), 1, "count %u after a Log of %d slots, want 1", record_count(),
                  SLOTS);
    zassert_equal(record_unsent_count(), 1, "unsent %u, want 1", record_unsent_count());
    zassert_equal(record_lost_count(), 0, "lost %u, want 0", record_lost_count());
}

ZTEST(record, test_meta_with_a_bad_slot_count)
{
    const uint16_t bad[] = { 3, 2048 };
    uint16_t next_id;

    (void)put_n(1, false);
    next_id = record_next_id();
    for (size_t i = 0; i < ARRAY_SIZE(bad); i++) {
        save_meta(500, 0, bad[i]);
        zassert_ok(settings_load_subtree(ROOT));
        zassert_equal(record_next_id(), next_id,
                      "next ID %u after a meta with %u slots, want %u as before", record_next_id(),
                      bad[i], next_id);
        zassert_equal(record_count(), 1, "count %u after a meta with %u slots, want 1",
                      record_count(), bad[i]);
    }
}

ZTEST(record, test_unsent_counts_a_slot_outside_the_live_range)
{
    const uint8_t slot[HDR_LEN + 3] = { 0, 3, 7, 8, 9 };
    char key[KEY_LEN];

    zassert_equal(record_count(), 0, "count %u after a clear, want 0", record_count());
    snprintf(key, sizeof(key), ROOT "/r/%d", SLOTS - 1);
    zassert_ok(settings_save_one(key, slot, sizeof(slot)));
    zassert_ok(settings_load_subtree(ROOT));
    zassert_equal(record_unsent_count(), 0, "unsent %u with one stray slot and count 0, want 0",
                  record_unsent_count());
}

ZTEST(record, test_oldest_id)
{
    uint16_t first = 0;
    uint16_t last = 0;

    zassert_equal(record_oldest_id(), record_next_id(), "oldest ID %u of an empty Log, want %u",
                  record_oldest_id(), record_next_id());
    first = put_n(1, false);
    zassert_equal(record_oldest_id(), first, "oldest ID %u after one put, want %u",
                  record_oldest_id(), first);
    for (int i = 0; i < SLOTS; i++) {
        last = put_n(i, false);
    }
    zassert_equal(record_oldest_id(), (uint16_t)(last - SLOTS + 1),
                  "oldest ID %u of a full Log ending at %u, want %u", record_oldest_id(), last,
                  (uint16_t)(last - SLOTS + 1));
}
