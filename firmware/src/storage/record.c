#include "storage/record.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#define SLOTS        CONFIG_RECORD_SLOTS
#define ROOT         CONFIG_RECORD_SETTINGS_ROOT
#define HDR          2
#define SLOT_KEY_LEN 16
#define SLOT_BUF_LEN (HDR + RECORD_MAX_LEN)
#define META_LEN     (4 * sizeof(uint16_t) + sizeof(uint32_t))
#define SLOTS_MAX    1024

struct record_meta {
    uint16_t next_id;
    uint16_t count;
    uint32_t lost;
    uint16_t boot;
    uint16_t slots;
};

struct slot {
    uint8_t sent;
    uint8_t len;
    uint8_t valid;
};

LOG_MODULE_REGISTER(record, LOG_LEVEL_INF);

BUILD_ASSERT(65536 % SLOTS == 0, "CONFIG_RECORD_SLOTS must be a power of 2");
BUILD_ASSERT(SLOTS <= SLOTS_MAX, "CONFIG_RECORD_SLOTS is above SLOTS_MAX");
BUILD_ASSERT(sizeof(ROOT "/r/") + 4 <= SLOT_KEY_LEN,
             "CONFIG_RECORD_SETTINGS_ROOT is too long for a slot key of a larger Log");

#define SLOT_DIGITS ((SLOTS - 1) < 10 ? 1 : ((SLOTS - 1) < 100 ? 2 : 3))

BUILD_ASSERT(sizeof(ROOT "/r/") + SLOT_DIGITS <= SLOT_KEY_LEN,
             "CONFIG_RECORD_SETTINGS_ROOT is too long for the slot key buffer");
BUILD_ASSERT(sizeof(ROOT "/meta") <= SLOT_KEY_LEN,
             "CONFIG_RECORD_SETTINGS_ROOT is too long for the meta key buffer");

static struct record_meta m;
static struct slot mirror[SLOTS];
static bool inited;
static bool fault;
static uint16_t load_unsent;
static uint16_t stale_slots;
static K_MUTEX_DEFINE(lock);

#ifdef CONFIG_RECORD_TEST_READ_FAULT
static uint16_t read_fault_id;
static uint32_t read_fault_left;
static uint32_t read_fault_hits;
#endif

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
static uint32_t meta_fault_left;
#endif

#ifdef CONFIG_RECORD_TEST_MARK_FAULT
static uint32_t mark_fault_left;
#endif

static void meta_decode(const uint8_t *in, struct record_meta *meta)
{
    meta->next_id = sys_get_le16(in);
    in += sizeof(uint16_t);
    meta->count = sys_get_le16(in);
    in += sizeof(uint16_t);
    meta->lost = sys_get_le32(in);
    in += sizeof(uint32_t);
    meta->boot = sys_get_le16(in);
    in += sizeof(uint16_t);
    meta->slots = sys_get_le16(in);
}

static void meta_encode(const struct record_meta *meta, uint8_t *out)
{
    memset(out, 0, META_LEN);
    sys_put_le16(meta->next_id, out);
    out += sizeof(uint16_t);
    sys_put_le16(meta->count, out);
    out += sizeof(uint16_t);
    sys_put_le32(meta->lost, out);
    out += sizeof(uint32_t);
    sys_put_le16(meta->boot, out);
    out += sizeof(uint16_t);
    sys_put_le16(meta->slots, out);
}

static bool slots_valid(uint16_t slots)
{
    return slots <= SLOTS_MAX && (slots & (slots - 1)) == 0;
}

static int set_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg)
{
    const char *next;

    if (settings_name_steq(key, "meta", &next) && !next) {
        uint8_t bytes[META_LEN];
        struct record_meta stored;

        if (len != META_LEN || read_cb(arg, bytes, sizeof(bytes)) != (ssize_t)META_LEN) {
            return -EIO;
        }
        meta_decode(bytes, &stored);
        if (!slots_valid(stored.slots)) {
            return -EIO;
        }
        m = stored;
        m.count = MIN(m.count, SLOTS);
        return 0;
    }

    if (settings_name_steq(key, "r", &next) && next) {
        unsigned long s = strtoul(next, NULL, 10);
        uint8_t hdr[HDR];

        if (len >= HDR && read_cb(arg, hdr, HDR) == HDR) {
            if (!hdr[0]) {
                load_unsent++;
            }
            if (s < SLOTS) {
                mirror[s] = (struct slot){ hdr[0], hdr[1], 1 };
            }
        }
    }
    return 0;
}

static int commit_cb(void)
{
    if (m.slots != 0 && m.slots != SLOTS) {
        LOG_WRN("Log written with %u slots, this build has %d: %u Records dropped, %u unsent",
                m.slots, SLOTS, m.count, load_unsent);
        stale_slots = MAX(stale_slots, m.slots);
        m.lost += load_unsent;
        m.count = 0;
    }
    m.slots = SLOTS;
    load_unsent = 0;
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(hs, ROOT, NULL, set_cb, commit_cb, NULL);

static void slot_key(char key[SLOT_KEY_LEN], uint16_t id)
{
    snprintf(key, SLOT_KEY_LEN, ROOT "/r/%u", id % SLOTS);
}

static int delete_stale_slots(void)
{
    char key[SLOT_KEY_LEN];

    if (!stale_slots) {
        return 0;
    }
    for (uint16_t s = 0; s < MAX(stale_slots, SLOTS); s++) {
        snprintf(key, SLOT_KEY_LEN, ROOT "/r/%u", s);
        if (settings_delete(key)) {
            return -EIO;
        }
        if (s < SLOTS) {
            mirror[s].valid = 0;
        }
    }
    stale_slots = 0;
    return 0;
}

static int rd_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    uint8_t *buf = param;
    const ssize_t n = read_cb(arg, buf, SLOT_BUF_LEN);

    if (n < HDR || (size_t)n != len || len != HDR + (size_t)buf[1]) {
        buf[1] = 0;
        return -EIO;
    }
    return 1;
}

static int rd_slot(uint16_t id, uint8_t *buf)
{
    char key[SLOT_KEY_LEN];

    buf[1] = 0;
#ifdef CONFIG_RECORD_TEST_READ_FAULT
    if (read_fault_left > 0 && id == read_fault_id) {
        read_fault_left--;
        read_fault_hits++;
        return -EIO;
    }
#endif
    slot_key(key, id);
    if (settings_load_subtree_direct(key, rd_cb, buf) || buf[1] < 1 || buf[1] > RECORD_MAX_LEN) {
        return -EIO;
    }
    return 0;
}

static int wr_slot(uint16_t id, bool sent, const uint8_t *rec, size_t len)
{
    uint8_t buf[SLOT_BUF_LEN] = { sent, len };
    char key[SLOT_KEY_LEN];

    memcpy(buf + HDR, rec, len);
    slot_key(key, id);
    return settings_save_one(key, buf, HDR + len) ? -EIO : 0;
}

static int wr_meta(const struct record_meta *nm)
{
#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
    if (meta_fault_left > 0) {
        meta_fault_left--;
        return -EIO;
    }
#endif
    uint8_t bytes[META_LEN];

    meta_encode(nm, bytes);
    return settings_save_one(ROOT "/meta", bytes, sizeof(bytes)) ? -EIO : 0;
}

static uint16_t oldest_id(void)
{
    return (uint16_t)(m.next_id - m.count);
}

static int out(uint16_t id, uint8_t *rec, size_t *len, bool *sent)
{
    uint8_t buf[SLOT_BUF_LEN];
    int rc = rd_slot(id, buf);

    if (!rc) {
        memcpy(rec, buf + HDR, buf[1]);
        *len = buf[1];
        if (sent) {
            *sent = buf[0];
        }
    }
    return rc;
}

int record_init(void)
{
    int rc = 0;

    k_mutex_lock(&lock, K_FOREVER);
    if (!inited) {
        struct record_meta nm;

        rc = settings_subsys_init();
        if (!rc) {
            rc = settings_load_subtree(ROOT);
        }
        if (!rc) {
            rc = delete_stale_slots();
        }
        nm = m;
        nm.boot++;
        if (!rc && wr_meta(&nm) == 0) {
            m = nm;
            inited = true;
        } else if (!rc) {
            rc = -EIO;
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

int record_put(const uint8_t *rec, size_t len, bool sent, uint16_t *id)
{
    struct record_meta nm;
    uint16_t slot;
    int rc;

    if (len < 1 || len > RECORD_MAX_LEN) {
        return -EMSGSIZE;
    }
    k_mutex_lock(&lock, K_FOREVER);
    nm = m;
    slot = m.next_id % SLOTS;
    if (fault) {
        rc = -EIO;
    } else {
        if (m.count == SLOTS && mirror[slot].valid && !mirror[slot].sent) {
            nm.lost++;
        }
        nm.next_id++;
        if (nm.count < SLOTS) {
            nm.count++;
        }
        rc = wr_slot(m.next_id, sent, rec, len);
        if (!rc) {
            rc = wr_meta(&nm);
        }
    }
    if (!rc) {
        if (id) {
            *id = m.next_id;
        }
        mirror[slot] = (struct slot){ sent, len, 1 };
        m = nm;
    }
    k_mutex_unlock(&lock);
    return rc;
}

uint16_t record_next_id(void)
{
    uint16_t next_id;

    k_mutex_lock(&lock, K_FOREVER);
    next_id = m.next_id;
    k_mutex_unlock(&lock);
    return next_id;
}

uint16_t record_oldest_id(void)
{
    uint16_t oldest;

    k_mutex_lock(&lock, K_FOREVER);
    oldest = oldest_id();
    k_mutex_unlock(&lock);
    return oldest;
}

int record_mark_sent(uint16_t id)
{
    uint8_t buf[SLOT_BUF_LEN];
    int rc = -ENOENT;

    k_mutex_lock(&lock, K_FOREVER);
#ifdef CONFIG_RECORD_TEST_MARK_FAULT
    if (mark_fault_left > 0) {
        mark_fault_left--;
        k_mutex_unlock(&lock);
        return -EIO;
    }
#endif
    if ((uint16_t)(id - oldest_id()) < m.count) {
        rc = rd_slot(id, buf);
        if (!rc && !buf[0]) {
            rc = wr_slot(id, true, buf + HDR, buf[1]);
            if (!rc) {
                mirror[id % SLOTS].sent = 1;
            }
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

int record_next_unsent(uint16_t from, uint8_t *rec, size_t *len, uint16_t *id)
{
    uint16_t start;
    int rc = -ENOENT;

    k_mutex_lock(&lock, K_FOREVER);
    start = (uint16_t)(from - oldest_id());
    if (start > m.count) {
        start = 0;
    }
    for (uint16_t i = start; i < m.count; i++) {
        const uint16_t cur = oldest_id() + i;

        if (mirror[cur % SLOTS].valid && !mirror[cur % SLOTS].sent) {
            rc = out(cur, rec, len, NULL);
            *id = cur;
            break;
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

int record_peek(uint16_t back, uint8_t *rec, size_t *len, uint16_t *id, bool *sent)
{
    int rc = -ENOENT;

    k_mutex_lock(&lock, K_FOREVER);
    if (back < m.count) {
        uint16_t cur = m.next_id - 1 - back;

        rc = out(cur, rec, len, sent);
        if (!rc && id) {
            *id = cur;
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

uint16_t record_count(void)
{
    uint16_t count;

    k_mutex_lock(&lock, K_FOREVER);
    count = m.count;
    k_mutex_unlock(&lock);
    return count;
}

uint16_t record_unsent_count(void)
{
    uint16_t n = 0;

    k_mutex_lock(&lock, K_FOREVER);
    for (uint16_t i = 0; i < m.count; i++) {
        const uint16_t slot = (uint16_t)(oldest_id() + i) % SLOTS;

        n += mirror[slot].valid && !mirror[slot].sent;
    }
    k_mutex_unlock(&lock);
    return n;
}

uint32_t record_lost_count(void)
{
    uint32_t lost;

    k_mutex_lock(&lock, K_FOREVER);
    lost = m.lost;
    k_mutex_unlock(&lock);
    return lost;
}

uint16_t record_session_id(void)
{
    uint16_t boot;

    k_mutex_lock(&lock, K_FOREVER);
    boot = m.boot;
    k_mutex_unlock(&lock);
    return boot;
}

int record_clear(void)
{
    struct record_meta nm;
    char key[SLOT_KEY_LEN];
    int rc = 0;

    k_mutex_lock(&lock, K_FOREVER);
    for (uint16_t i = 0; i < SLOTS && !rc; i++) {
        if (mirror[i].valid) {
            slot_key(key, i);
            rc = settings_delete(key) ? -EIO : 0;
            if (!rc) {
                mirror[i].valid = 0;
            }
        }
    }
    if (!rc) {
        rc = delete_stale_slots();
    }
    nm = m;
    nm.count = 0;
    nm.lost = 0;
    if (!rc) {
        rc = wr_meta(&nm);
    }
    if (!rc) {
        m = nm;
    }
    k_mutex_unlock(&lock);
    return rc;
}

#ifdef CONFIG_BENCH_HOOKS
void record_inject_fault(bool on)
{
    fault = on;
}
#endif

#ifdef CONFIG_RECORD_TEST_READ_FAULT
void record_test_fail_reads(uint16_t id, uint32_t n)
{
    k_mutex_lock(&lock, K_FOREVER);
    read_fault_id = id;
    read_fault_left = n;
    read_fault_hits = 0;
    k_mutex_unlock(&lock);
}

uint32_t record_test_failed_reads(void)
{
    uint32_t n;

    k_mutex_lock(&lock, K_FOREVER);
    n = read_fault_hits;
    k_mutex_unlock(&lock);
    return n;
}
#endif

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
void record_test_fail_meta_writes(uint32_t n)
{
    k_mutex_lock(&lock, K_FOREVER);
    meta_fault_left = n;
    k_mutex_unlock(&lock);
}
#endif

#ifdef CONFIG_RECORD_TEST_MARK_FAULT
void record_test_fail_marks(uint32_t n)
{
    k_mutex_lock(&lock, K_FOREVER);
    mark_fault_left = n;
    k_mutex_unlock(&lock);
}
#endif

#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>

static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
    uint16_t n = argc > 1 ? strtoul(argv[1], NULL, 10) : 5;

    for (uint16_t b = 0; b < n; b++) {
        uint8_t rec[RECORD_MAX_LEN];
        char hex[2 * RECORD_MAX_LEN + 1];
        size_t len;
        uint16_t id;
        bool sent;

        if (record_peek(b, rec, &len, &id, &sent)) {
            break;
        }
        for (size_t i = 0; i < len; i++) {
            snprintf(hex + 2 * i, 3, "%02x", rec[i]);
        }
        shell_print(sh, "id=%u sent=%d len=%u %s", id, sent, (unsigned)len, hex);
    }
    return 0;
}

static int cmd_stat(const struct shell *sh, size_t argc, char **argv)
{
    shell_print(sh, "count=%u unsent=%u lost=%u session=%u slots=%d", record_count(),
                record_unsent_count(), (unsigned)record_lost_count(), record_session_id(), SLOTS);
    return 0;
}

static int cmd_clear(const struct shell *sh, size_t argc, char **argv)
{
    return record_clear();
}

#ifdef CONFIG_BENCH_HOOKS
static int cmd_fault(const struct shell *sh, size_t argc, char **argv)
{
    record_inject_fault(atoi(argv[1]) != 0);
    return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub, SHELL_CMD_ARG(list, NULL, "[n]", cmd_list, 1, 1),
                               SHELL_CMD(stat, NULL, "Counters", cmd_stat),
                               SHELL_CMD(clear, NULL, "Erase all records", cmd_clear),
                               SHELL_CMD_ARG(fault, NULL, "<0|1>", cmd_fault, 2, 0),
                               SHELL_SUBCMD_SET_END);
#else
SHELL_STATIC_SUBCMD_SET_CREATE(sub, SHELL_CMD_ARG(list, NULL, "[n]", cmd_list, 1, 1),
                               SHELL_CMD(stat, NULL, "Counters", cmd_stat),
                               SHELL_CMD(clear, NULL, "Erase all records", cmd_clear),
                               SHELL_SUBCMD_SET_END);
#endif
SHELL_SUBCMD_ADD((hs), store, &sub, "Record store", NULL, 1, 0);
#endif
