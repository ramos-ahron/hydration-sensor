#include "storage/record.h"

#include <errno.h>
#include <irq_ctrl.h>
#include <nsi_cpu_if.h>
#include <nsi_main_semipublic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>

#define FUZZ_IRQ         31
#define FUZZ_RUN_US      USEC_PER_SEC
#define FUZZ_ROOT        CONFIG_RECORD_SETTINGS_ROOT
#define FUZZ_META_KEY    FUZZ_ROOT "/meta"
#define FUZZ_KEY_LEN     24
#define FUZZ_OVERRUN_LEN 4
#define FUZZ_VALUE_MAX   (RECORD_MAX_LEN + FUZZ_OVERRUN_LEN)

struct fuzz_input {
    const uint8_t *data;
    size_t size;
};

BUILD_ASSERT(CONFIG_RECORD_SLOTS <= 8, "one input byte selects the stored slots");

static const uint8_t zero_value[FUZZ_VALUE_MAX];
static struct fuzz_input input;
static bool case_done;
static K_SEM_DEFINE(case_sem, 0, 1);

NATIVE_SIMULATOR_IF int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void require(bool holds)
{
    if (!holds) {
        __builtin_trap();
    }
}

static const uint8_t *take(struct fuzz_input *in, size_t n)
{
    const uint8_t *p = in->data;

    if (in->size < n) {
        return NULL;
    }
    in->data += n;
    in->size -= n;
    return p;
}

static void slot_key(char key[FUZZ_KEY_LEN], uint16_t slot)
{
    require(snprintf(key, FUZZ_KEY_LEN, FUZZ_ROOT "/r/%u", slot) < FUZZ_KEY_LEN);
}

static void store(struct fuzz_input *in, const char *key)
{
    const uint8_t *len = take(in, 1);
    const uint8_t *value = NULL;
    size_t value_len = 0;

    if (len) {
        value_len = MIN(*len, FUZZ_VALUE_MAX);
        value = take(in, value_len);
    }
    if (value && value_len > 0) {
        require(settings_save_one(key, value, value_len) == 0);
    }
}

static void reset_log(void)
{
    char key[FUZZ_KEY_LEN];

    require(record_clear() == 0);
    for (uint16_t slot = 0; slot < CONFIG_RECORD_SLOTS; slot++) {
        slot_key(key, slot);
        require(settings_delete(key) == 0);
    }
    require(settings_save_one(FUZZ_META_KEY, zero_value, sizeof(zero_value)) == 0);
    require(settings_load_subtree(FUZZ_ROOT) == 0);
}

static void check_read(int rc, size_t len)
{
    if (rc == 0) {
        require(len >= 1 && len <= RECORD_MAX_LEN);
    } else {
        require(rc == -EIO || rc == -ENOENT);
    }
}

static void check_reads(void)
{
    uint8_t rec[RECORD_MAX_LEN];
    size_t len = 0;
    uint16_t id = 0;
    bool sent = false;
    const uint16_t count = record_count();
    const uint16_t next_id = record_next_id();
    const uint16_t oldest = (uint16_t)(next_id - count);
    uint16_t from = oldest;
    uint32_t calls = 0;
    int rc;

    require(count <= CONFIG_RECORD_SLOTS);
    require(record_unsent() <= count);
    do {
        require(calls++ <= count);
        rc = record_next_unsent(from, rec, &len, &id);
        check_read(rc, len);
        if (rc != -ENOENT) {
            const uint16_t offset = (uint16_t)(id - oldest);

            require(offset >= (uint16_t)(from - oldest) && offset < count);
            if (rc == 0) {
                uint16_t peek_id = 0;

                require(record_store_peek((uint16_t)(next_id - 1 - id), rec, &len, &peek_id, &sent)
                        == 0);
                require(peek_id == id && !sent);
            }
            from = (uint16_t)(id + 1);
        }
    } while (rc != -ENOENT);
    for (uint16_t back = 0; back <= MIN(count, 2 * CONFIG_RECORD_SLOTS); back++) {
        check_read(record_store_peek(back, rec, &len, &id, &sent), len);
    }
}

static void run_case(struct fuzz_input in)
{
    char key[FUZZ_KEY_LEN];
    const uint8_t *slots = take(&in, 1);

    reset_log();
    if (!slots) {
        return;
    }
    store(&in, FUZZ_META_KEY);
    for (uint16_t slot = 0; slot < CONFIG_RECORD_SLOTS; slot++) {
        if (*slots & BIT(slot)) {
            slot_key(key, slot);
            store(&in, key);
        }
    }
    require(settings_load_subtree(FUZZ_ROOT) == 0);
    check_reads();
}

static void case_isr(const void *arg)
{
    ARG_UNUSED(arg);
    k_sem_give(&case_sem);
}

int main(void)
{
    require(record_init() == 0);
    IRQ_CONNECT(FUZZ_IRQ, 0, case_isr, NULL, 0);
    irq_enable(FUZZ_IRQ);
    while (true) {
        k_sem_take(&case_sem, K_FOREVER);
        run_case(input);
        case_done = true;
    }
    return 0;
}

NATIVE_SIMULATOR_IF int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static bool started;

    if (!started) {
        nsi_init(0, NULL);
        started = true;
    }
    input = (struct fuzz_input){ data, size };
    case_done = false;
    hw_irq_ctrl_set_irq(FUZZ_IRQ);
    nsi_exec_for(FUZZ_RUN_US);
    require(case_done);
    return 0;
}
