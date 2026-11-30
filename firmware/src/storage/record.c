#include "storage/record.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#define SLOTS        CONFIG_RECORD_SLOTS
#define ROOT         CONFIG_RECORD_SETTINGS_ROOT
#define HDR          2
#define SLOT_KEY_LEN 16
#define SLOT_BUF_LEN (HDR + RECORD_MAX_LEN)

struct meta {
    uint16_t next_id;
    uint16_t count;
    uint32_t lost;
    uint16_t boot;
};

struct slot {
    uint8_t sent;
    uint8_t len;
    uint8_t valid;
};

LOG_MODULE_REGISTER(record, LOG_LEVEL_INF);

// slot_key() uses id % SLOTS. The slot sequence stays continuous at the 16-bit ID wrap only
// if SLOTS divides 65536.
BUILD_ASSERT(65536 % SLOTS == 0, "CONFIG_RECORD_SLOTS must be a power of 2");

/*
 * The longest slot key is ROOT "/r/" plus the decimal digits of SLOTS - 1, plus the NUL.
 * CONFIG_RECORD_SLOTS has the range 4 to 512, so SLOTS - 1 has 1 to 3 digits. The count below
 * is right for any value up to 999. A longer key would be cut by snprintf() and slots would
 * share one key.
 */
#define SLOT_DIGITS ((SLOTS - 1) < 10 ? 1 : ((SLOTS - 1) < 100 ? 2 : 3))

BUILD_ASSERT(sizeof(ROOT "/r/") + SLOT_DIGITS <= SLOT_KEY_LEN,
             "CONFIG_RECORD_SETTINGS_ROOT is too long for the slot key buffer");
BUILD_ASSERT(sizeof(ROOT "/meta") <= SLOT_KEY_LEN,
             "CONFIG_RECORD_SETTINGS_ROOT is too long for the meta key buffer");

static struct meta m;
static struct slot mirror[SLOTS];
static bool inited;
/* Only the bench hook record_inject_fault() sets it. Without CONFIG_BENCH_HOOKS it stays false. */
static bool fault;
static K_MUTEX_DEFINE(lock);

#ifdef CONFIG_RECORD_TEST_READ_FAULT
static uint16_t read_fault_id;
static uint32_t read_fault_left;
static uint32_t read_fault_hits;
#endif  // CONFIG_RECORD_TEST_READ_FAULT

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
static uint32_t meta_fault_left;
#endif  // CONFIG_RECORD_TEST_META_WRITE_FAULT

/**
 * @brief Copies one saved key from flash into RAM.
 *
 * Zephyr calls this function one time for each key under the settings root,
 * CONFIG_RECORD_SETTINGS_ROOT ("hs" in the app). The calls occur while record_init()
 * runs settings_load_subtree(ROOT). Zephyr removes the "<root>/" prefix first, so
 * @p key is "meta" or "r/<slot>".
 *
 *   Key          Action                         RAM result (example values)
 *   ---------    ---------------------------    ------------------------------------
 *   "meta"       copy all 12 bytes         -->  m = { next_id 70, count 64,
 *                                                     lost 3, boot 5 }
 *   "r/0"        copy the 2-byte header    -->  mirror[0] = { sent 1, len 18, valid 1 }
 *   "r/6"        copy the 2-byte header    -->  mirror[6] = { sent 0, len 18, valid 1 }
 *   other key    ignore                         no change
 *
 * A slot value in flash has this layout. This function reads only bytes 0 and 1.
 *
 *   byte 0     byte 1     bytes 2 to (len + 1)
 *   [ sent ]   [ len ]    [ record, len bytes ]
 *   '--- header (HDR) ---'
 *
 * The mirror is a RAM table with one summary for each slot. The record bytes stay
 * in flash.
 *
 * This function ignores a slot key in these conditions:
 *   - The slot number is SLOTS or more.
 *   - The saved value is shorter than HDR bytes.
 *   - The read of the header fails.
 *
 * @param[in] key      Key name, without the "<root>/" prefix.
 * @param[in] len      Size of the saved value in bytes.
 * @param[in] read_cb  Function that copies bytes of the saved value into a buffer.
 * @param[in] arg      Value to give to @p read_cb. Do not change it.
 *
 * @retval 0     The key loaded, the key is not one of ours, or the function
 *               ignored a slot key.
 * @retval -EIO  The read of "meta" failed.
 */
static int set_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg)
{
    const char *next;

    // An exact match sets next to NULL.
    if (settings_name_steq(key, "meta", &next) && !next) {
        return read_cb(arg, &m, sizeof(m)) < 0 ? -EIO : 0;
    }

    if (settings_name_steq(key, "r", &next) && next) {
        unsigned long s = strtoul(next, NULL, 10);
        uint8_t hdr[HDR];

        // This load does not check the length byte. rd_slot() checks it before each copy.
        if (s < SLOTS && len >= HDR && read_cb(arg, hdr, HDR) == HDR) {
            mirror[s] = (struct slot){ hdr[0], hdr[1], 1 };
        }
    }
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(hs, ROOT, NULL, set_cb, NULL, NULL);

/**
 * @brief Writes the settings key for the slot that holds record @p id.
 *
 * The slot number is @p id modulo SLOTS. For example, with 64 slots, ID 70 gives
 * "hs/r/6" (the root is CONFIG_RECORD_SETTINGS_ROOT).
 *
 * @param[out] key  Receives the key. Must hold SLOT_KEY_LEN bytes.
 * @param[in]  id   Record ID.
 */
static void slot_key(char key[SLOT_KEY_LEN], uint16_t id)
{
    snprintf(key, SLOT_KEY_LEN, ROOT "/r/%u", id % SLOTS);
}

/**
 * @brief Copies one slot value into a buffer during settings_load_subtree_direct().
 *
 * rd_slot() gives this function to Zephyr. Zephyr calls it for the slot key.
 *
 * @param[in]  key      Key name. This function does not use it.
 * @param[in]  len      Size of the saved value in bytes.
 * @param[in]  read_cb  Function that copies bytes of the saved value into a buffer.
 * @param[in]  arg      Value to give to @p read_cb. Do not change it.
 * @param[out] param    Buffer that receives the value. Must hold SLOT_BUF_LEN bytes.
 *
 * @retval 1     The value is copied, and its size is HDR plus its length byte. The load stops.
 * @retval -EIO  The read failed, or the size does not agree with the length byte. The length
 *               byte in @p param is then 0.
 */
static int rd_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    uint8_t *buf = param;
    const ssize_t n = read_cb(arg, buf, SLOT_BUF_LEN);

    // settings_load_subtree_direct() returns 0 whatever this function returns. Length 0 makes
    // rd_slot() fail.
    if (n < HDR || (size_t)n != len || len != HDR + (size_t)buf[1]) {
        buf[1] = 0;
        return -EIO;
    }
    return 1;
}

/**
 * @brief Reads the slot value of record @p id from flash.
 *
 * The value is the 2-byte header and then the record bytes. See set_cb() for the layout.
 *
 * @param[in]  id   Record ID.
 * @param[out] buf  Receives the slot value. Must hold SLOT_BUF_LEN bytes.
 *
 * @retval 0     The slot value is in @p buf. Its length byte is 1 to RECORD_MAX_LEN.
 * @retval -EIO  The key is not in flash, the read failed or was short, or the length byte is
 *               out of range, or the test hook record_test_fail_reads() failed the read.
 */
static int rd_slot(uint16_t id, uint8_t *buf)
{
    char key[SLOT_KEY_LEN];

    // A missing key does not call rd_cb(). Length 0 then marks the slot as not read.
    buf[1] = 0;
#ifdef CONFIG_RECORD_TEST_READ_FAULT
    if (read_fault_left > 0 && id == read_fault_id) {
        read_fault_left--;
        read_fault_hits++;
        return -EIO;
    }
#endif  // CONFIG_RECORD_TEST_READ_FAULT
    slot_key(key, id);
    if (settings_load_subtree_direct(key, rd_cb, buf) || buf[1] < 1 || buf[1] > RECORD_MAX_LEN) {
        return -EIO;
    }
    return 0;
}

/**
 * @brief Writes record @p id and its header to its slot in flash.
 *
 * The new value replaces the old value in the slot. This function does not change
 * the mirror or the metadata.
 *
 * @param[in] id    Record ID.
 * @param[in] sent  true if the record is already sent.
 * @param[in] rec   Record bytes.
 * @param[in] len   Size of @p rec in bytes. Must range from 1 to RECORD_MAX_LEN.
 *
 * @retval 0     The write completed.
 * @retval -EIO  The write failed.
 */
static int wr_slot(uint16_t id, bool sent, const uint8_t *rec, size_t len)
{
    uint8_t buf[SLOT_BUF_LEN] = { sent, len };
    char key[SLOT_KEY_LEN];

    memcpy(buf + HDR, rec, len);
    slot_key(key, id);
    return settings_save_one(key, buf, HDR + len) ? -EIO : 0;
}

/**
 * @brief Writes the metadata to flash.
 *
 * This function does not change @c m. The caller copies @p nm into @c m after the
 * write completes.
 *
 * @param[in] nm  New metadata.
 *
 * @retval 0     The write completed.
 * @retval -EIO  The write failed, or the test hook record_test_fail_meta_writes() failed it.
 */
static int wr_meta(const struct meta *nm)
{
#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
    if (meta_fault_left > 0) {
        meta_fault_left--;
        return -EIO;
    }
#endif  // CONFIG_RECORD_TEST_META_WRITE_FAULT
    return settings_save_one(ROOT "/meta", nm, sizeof(*nm)) ? -EIO : 0;
}

/**
 * @brief Gives the ID of the oldest record in the log.
 *
 * The result is correct after the ID counter wraps at 65536. If the log is empty,
 * the result is equal to the next ID.
 *
 * @return ID of the oldest record.
 */
static uint16_t oldest_id(void)
{
    return (uint16_t)(m.next_id - m.count);
}

/**
 * @brief Reads record @p id from flash and copies it to the caller.
 *
 * The caller must hold @c lock.
 *
 * @param[in]  id    Record ID.
 * @param[out] rec   Receives the record. Must hold RECORD_MAX_LEN bytes.
 * @param[out] len   Receives the size of the record in bytes.
 * @param[out] sent  Receives the sent flag. Can be NULL.
 *
 * @retval 0     The record is copied.
 * @retval -EIO  The read failed. The outputs do not change.
 */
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
        struct meta nm;

        rc = settings_subsys_init();
        if (!rc) {
            rc = settings_load_subtree(ROOT);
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
    struct meta nm;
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
        // Write the record first and the metadata second. Then a power cut cannot leave
        // metadata that points to a missing record. A power cut between the two writes, or a
        // metadata write that fails, can replace the oldest record without a lost count. This is
        // accepted: the window is one NVS write. (Restored from 5af47ad, which 2040273 deleted.)
        // Two facts that 5af47ad did not state:
        //   - In a full log, the oldest ID now serves the new bytes until the next put succeeds,
        //     and m.lost does not change. record_next_unsent() goes by the mirror, which keeps
        //     the replaced record's sent flag until a reboot. The next put that succeeds writes
        //     this slot again and counts a lost record if that flag is 0. In a log that is not
        //     full, no ID serves the new bytes, and the next put overwrites them.
        //   - m.next_id does not change, so the next put gets the same ID. The record bytes keep
        //     their session and sequence, but state_measurement.c puts record_next_id() in the
        //     packet sequence, so the next record gets the same sequence. A record reported as
        //     -EIO can still reach the laptop, and the laptop then sees two different records
        //     with the same sequence. After a failed metadata write they also have the same
        //     session; after a power cut, record_init() gives the next record a new session.
        //     Nothing on the laptop deduplicates by record ID (tools/ble_decode.py:
        //     Reassembler.feed() and gap()).
        // m.next_id is the ID of this record. nm.next_id is the ID of the next record.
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
    return m.next_id;
}

int record_mark_sent(uint16_t id)
{
    uint8_t buf[SLOT_BUF_LEN];
    int rc = -ENOENT;

    k_mutex_lock(&lock, K_FOREVER);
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
    // Offset from the oldest ID, so the uint16 wrap is correct. Past m.count, the ring overwrote
    // the ID.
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

int record_store_peek(uint16_t back, uint8_t *rec, size_t *len, uint16_t *id, bool *sent)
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
    return m.count;
}

uint16_t record_unsent(void)
{
    uint16_t n = 0;

    k_mutex_lock(&lock, K_FOREVER);
    for (uint16_t i = 0; i < SLOTS; i++) {
        n += mirror[i].valid && !mirror[i].sent;
    }
    k_mutex_unlock(&lock);
    return n;
}

uint32_t record_lost(void)
{
    return m.lost;
}

uint16_t record_session_id(void)
{
    return m.boot;
}

int record_clear(void)
{
    struct meta nm;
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
#endif  // CONFIG_BENCH_HOOKS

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
#endif  // CONFIG_RECORD_TEST_READ_FAULT

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
void record_test_fail_meta_writes(uint32_t n)
{
    k_mutex_lock(&lock, K_FOREVER);
    meta_fault_left = n;
    k_mutex_unlock(&lock);
}
#endif  // CONFIG_RECORD_TEST_META_WRITE_FAULT

#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>

/**
 * @brief Shell command "hs store list [n]". Print the newest @p n records, newest first.
 *
 * The default for @p n is 5. Each line shows the ID, the sent flag, the size, and the
 * record bytes in hexadecimal. The list stops early if the log holds fewer records.
 *
 * @param[in] sh    Shell that received the command.
 * @param[in] argc  Number of arguments.
 * @param[in] argv  Arguments. The optional @c argv[1] is the number of records to print.
 *
 * @retval 0  Always.
 */
static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
    uint16_t n = argc > 1 ? strtoul(argv[1], NULL, 10) : 5;

    for (uint16_t b = 0; b < n; b++) {
        uint8_t rec[RECORD_MAX_LEN];
        char hex[2 * RECORD_MAX_LEN + 1];
        size_t len;
        uint16_t id;
        bool sent;

        if (record_store_peek(b, rec, &len, &id, &sent)) {
            break;
        }
        for (size_t i = 0; i < len; i++) {
            snprintf(hex + 2 * i, 3, "%02x", rec[i]);
        }
        shell_print(sh, "id=%u sent=%d len=%u %s", id, sent, (unsigned)len, hex);
    }
    return 0;
}

/**
 * @brief Shell command "hs store stat". Print the log counters.
 *
 * The counters are the record count, the unsent count, the lost count, the session ID,
 * and the number of slots.
 *
 * @param[in] sh    Shell that received the command.
 * @param[in] argc  Number of arguments. The function does not use this value.
 * @param[in] argv  Arguments. The function does not use these values.
 *
 * @retval 0  Always.
 */
static int cmd_stat(const struct shell *sh, size_t argc, char **argv)
{
    shell_print(sh, "count=%u unsent=%u lost=%u session=%u slots=%d", record_count(),
                record_unsent(), (unsigned)record_lost(), record_session_id(), SLOTS);
    return 0;
}

/**
 * @brief Shell command "hs store clear". Delete all records. See record_clear().
 *
 * @param[in] sh    Shell that received the command. The function does not use this value.
 * @param[in] argc  Number of arguments. The function does not use this value.
 * @param[in] argv  Arguments. The function does not use these values.
 *
 * @retval 0     All records are deleted.
 * @retval -EIO  A delete or write failed.
 */
static int cmd_clear(const struct shell *sh, size_t argc, char **argv)
{
    return record_clear();
}

#ifdef CONFIG_BENCH_HOOKS
/**
 * @brief Shell command "hs store fault <0|1>". Set the bench fault. See record_inject_fault().
 *
 * The command exists only with CONFIG_BENCH_HOOKS.
 *
 * A number other than 0 makes record_put() fail with -EIO. 0 stops the fault. A value
 * that is not a number counts as 0.
 *
 * @param[in] sh    Shell that received the command. The function does not use this value.
 * @param[in] argc  Number of arguments. The function does not use this value.
 * @param[in] argv  Arguments. @c argv[1] is the fault value.
 *
 * @retval 0  Always.
 */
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
#endif  // CONFIG_BENCH_HOOKS
SHELL_SUBCMD_ADD((hs), store, &sub, "Record store", NULL, 1, 0);
#endif  // CONFIG_SHELL
