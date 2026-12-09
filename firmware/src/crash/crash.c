#include "crash/crash.h"
#include "crash/crash_log.h"
#include "crash/crash_report.h"

#include <errno.h>
#include <string.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/section_tags.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#ifndef HS_GIT_VERSION
#define HS_GIT_VERSION "unknown"
#endif

#define ROOT             CONFIG_CRASH_REPORT_SETTINGS_ROOT
#define BLOCK_MAGIC      0x48435242u
#define BUILD_ID_LEN     20
#define NOTE_HEADER_LEN  12
#define NOTE_ALIGN       4
#define NOTE_NAME_GNU    "GNU"
#define NT_GNU_BUILD_ID  3u
#define BASIC_FRAME_LEN  32u
#define XPSR_ALIGN_BIT   BIT(9)
#define ALIGN_PAD_LEN    4u
#define RESET_CRASH_MASK (RESET_WATCHDOG | RESET_CPU_LOCKUP)
#define BUS_FAULT_ADDR   0xFFFFFFF0u

struct crash_block {
    uint32_t magic;
    uint16_t len;
    uint8_t bytes[CRASH_REPORT_MAX_LEN];
};

struct load_ctx {
    uint8_t *buf;
    size_t cap;
    size_t len;
    bool found;
    int rc;
};

LOG_MODULE_REGISTER(crash, LOG_LEVEL_INF);

BUILD_ASSERT(sizeof(((struct crash_report *)0)->build_id) == BUILD_ID_LEN,
             "the report holds a SHA-1 GNU build ID");
BUILD_ASSERT(sizeof(((struct crash_report *)0)->stack) == CRASH_STACK_LEN,
             "struct crash_cpu and the report agree on the stack snapshot size");
BUILD_ASSERT(sizeof(((struct crash_report *)0)->thread) == CRASH_THREAD_LEN,
             "struct crash_cpu and the report agree on the thread name size");

extern const uint8_t hs_build_id_note[] __attribute__((weak));

static struct crash_block blocks[CRASH_SLOT_COUNT] __noinit;
static struct crash_report scratch;
static uint8_t io_buf[CRASH_REPORT_MAX_LEN];
static const char *const keys[CRASH_SLOT_COUNT] = { ROOT "/crash", ROOT "/failure" };
static K_MUTEX_DEFINE(lock);

#ifdef CONFIG_CRASH_TEST_WRITE_FAULT
static uint32_t write_fault_left;
#endif

static void build_id_fill(uint8_t out[BUILD_ID_LEN])
{
    const uint8_t *note = hs_build_id_note;

    memset(out, 0, BUILD_ID_LEN);
    if (note == NULL) {
        return;
    }

    const uint32_t name_len = sys_get_le32(&note[0]);
    const uint32_t desc_len = sys_get_le32(&note[4]);
    const uint32_t type = sys_get_le32(&note[8]);

    if (name_len != sizeof(NOTE_NAME_GNU)
        || type != NT_GNU_BUILD_ID
        || memcmp(&note[NOTE_HEADER_LEN], NOTE_NAME_GNU, sizeof(NOTE_NAME_GNU)) != 0) {
        return;
    }
    memcpy(out, &note[NOTE_HEADER_LEN + ROUND_UP(name_len, NOTE_ALIGN)],
           MIN(desc_len, (uint32_t)BUILD_ID_LEN));
}

static void report_start(struct crash_report *report, crash_kind_e kind, uint32_t uptime_s)
{
    memset(report, 0, sizeof(*report));
    report->version = CRASH_REPORT_VERSION;
    report->kind = (uint8_t)kind;
    report->latest_kind = (uint8_t)kind;
    report->uptime_s = uptime_s;
    build_id_fill(report->build_id);
    strncpy((char *)report->git_version, HS_GIT_VERSION, sizeof(report->git_version));
}

static bool block_valid(crash_slot_e slot)
{
    return blocks[slot].magic == BLOCK_MAGIC
           && blocks[slot].len >= CRASH_REPORT_MIN_LEN
           && blocks[slot].len <= CRASH_REPORT_MAX_LEN;
}

static void block_clear(crash_slot_e slot)
{
    blocks[slot].magic = 0;
    blocks[slot].len = 0;
}

static uint32_t uptime_now_s(void)
{
    return (uint32_t)(k_uptime_get() / MSEC_PER_SEC);
}

static int block_fill(crash_slot_e slot, const struct crash_report *report)
{
    size_t len;
    int rc;

    blocks[slot].magic = 0;
    rc = crash_report_encode(report, blocks[slot].bytes, sizeof(blocks[slot].bytes), &len);

    if (rc == 0) {
        blocks[slot].len = (uint16_t)len;
        blocks[slot].magic = BLOCK_MAGIC;
    }
    return rc;
}

static int save(crash_slot_e slot, const uint8_t *bytes, size_t len)
{
#ifdef CONFIG_CRASH_TEST_WRITE_FAULT
    if (write_fault_left > 0) {
        write_fault_left--;
        return -EIO;
    }
#endif
    return settings_save_one(keys[slot], bytes, len) ? -EIO : 0;
}

static int load_cb(const char *key, size_t len, settings_read_cb read_cb, void *arg, void *param)
{
    struct load_ctx *ctx = param;
    ssize_t n;

    ARG_UNUSED(key);
    if (len == 0) {
        return 1;
    }
    if (len > ctx->cap) {
        ctx->rc = -EMSGSIZE;
        return 1;
    }
    n = read_cb(arg, ctx->buf, len);
    if (n < 0 || (size_t)n != len) {
        ctx->rc = -EIO;
        return 1;
    }
    ctx->len = len;
    ctx->found = true;
    return 1;
}

static int load(crash_slot_e slot, uint8_t *buf, size_t cap, size_t *len)
{
    struct load_ctx ctx = { .buf = buf, .cap = cap };
    const int rc = settings_load_subtree_direct(keys[slot], load_cb, &ctx);

    if (rc != 0) {
        return -EIO;
    }
    if (ctx.rc != 0) {
        return ctx.rc;
    }
    if (!ctx.found) {
        return -ENOENT;
    }
    *len = ctx.len;
    return 0;
}

static int store_crash(crash_kind_e kind, const struct crash_report *report)
{
    size_t len;
    int rc = load(CRASH_SLOT_CRASH, io_buf, sizeof(io_buf), &len);

    if (rc == 0 && crash_report_note_later(io_buf, len, kind) == 0) {
        return save(CRASH_SLOT_CRASH, io_buf, len);
    }
    if (rc != 0 && rc != -ENOENT) {
        return rc;
    }
    rc = crash_report_encode(report, io_buf, sizeof(io_buf), &len);
    return rc ? rc : save(CRASH_SLOT_CRASH, io_buf, len);
}

static int copy_crash(uint32_t reset_cause)
{
    crash_kind_e kind = CRASH_KIND_NONE;
    int rc;

    if (block_valid(CRASH_SLOT_CRASH)) {
        if (crash_report_decode(blocks[CRASH_SLOT_CRASH].bytes, blocks[CRASH_SLOT_CRASH].len,
                                &scratch)
            == 0) {
            kind = (crash_kind_e)scratch.kind;
        } else {
            LOG_WRN("Crash report in RAM is not valid, dropped");
            block_clear(CRASH_SLOT_CRASH);
        }
    } else if ((reset_cause & RESET_CRASH_MASK) != 0) {
        kind = (reset_cause & RESET_WATCHDOG) != 0 ? CRASH_KIND_WATCHDOG : CRASH_KIND_LOCKUP;
        report_start(&scratch, kind, 0);
        scratch.log_len = (uint16_t)crash_log_snapshot(scratch.log, sizeof(scratch.log));
        (void)block_fill(CRASH_SLOT_CRASH, &scratch);
    }
    if (kind == CRASH_KIND_NONE) {
        return 0;
    }
    rc = store_crash(kind, &scratch);
    if (rc == 0) {
        block_clear(CRASH_SLOT_CRASH);
        LOG_WRN("Crash report saved (kind %d)", kind);
    }
    return rc;
}

static int copy_failure(void)
{
    int rc;

    if (!block_valid(CRASH_SLOT_FAILURE)) {
        return 0;
    }
    if (crash_report_decode(blocks[CRASH_SLOT_FAILURE].bytes, blocks[CRASH_SLOT_FAILURE].len,
                            &scratch)
        != 0) {
        LOG_WRN("Failure report in RAM is not valid, dropped");
        block_clear(CRASH_SLOT_FAILURE);
        return 0;
    }
    rc = save(CRASH_SLOT_FAILURE, blocks[CRASH_SLOT_FAILURE].bytes, blocks[CRASH_SLOT_FAILURE].len);
    if (rc == 0) {
        block_clear(CRASH_SLOT_FAILURE);
    }
    return rc;
}

uint32_t crash_frame_sp(uint32_t frame_addr, uint32_t xpsr)
{
    const uint32_t pad = (xpsr & XPSR_ALIGN_BIT) != 0 ? ALIGN_PAD_LEN : 0;

    return frame_addr + BASIC_FRAME_LEN + pad;
}

void crash_capture_fatal(unsigned int reason, const struct crash_cpu *cpu)
{
    struct crash_report *report = &scratch;

    report_start(report, CRASH_KIND_FATAL_ERROR, 0);
    report->fatal_reason = (uint8_t)MIN(reason, (unsigned int)UINT8_MAX);
    report->pc = cpu->pc;
    report->lr = cpu->lr;
    report->xpsr = cpu->xpsr;
    report->sp = cpu->sp;
    memcpy(report->stack, cpu->stack, sizeof(report->stack));
    memcpy(report->thread, cpu->thread, sizeof(report->thread));
    (void)block_fill(CRASH_SLOT_CRASH, report);
}

void crash_capture_fatal_log(void)
{
    scratch.log_len = (uint16_t)crash_log_snapshot_irq_locked(scratch.log, sizeof(scratch.log));
    (void)block_fill(CRASH_SLOT_CRASH, &scratch);
}

int crash_init(uint32_t reset_cause)
{
    int rc;
    int failure_rc;

    k_mutex_lock(&lock, K_FOREVER);
    rc = settings_subsys_init() ? -EIO : 0;
    if (rc == 0) {
        rc = copy_crash(reset_cause);
        failure_rc = copy_failure();
        rc = rc ? rc : failure_rc;
    }
    k_mutex_unlock(&lock);
    if (rc != 0) {
        LOG_WRN("report copy to flash failed (err %d), kept in RAM for the next boot", rc);
    }
    return rc;
}

int crash_failure_record(crash_kind_e kind, crash_init_step_e step, int err)
{
    int rc;

    if (kind != CRASH_KIND_SENSOR_FAULT
        && kind != CRASH_KIND_WRITE_ERROR
        && kind != CRASH_KIND_INIT_FAIL) {
        return -EINVAL;
    }
    if (step >= CRASH_INIT_STEP_COUNT) {
        return -EINVAL;
    }
    log_flush();
    k_mutex_lock(&lock, K_FOREVER);
    report_start(&scratch, kind, uptime_now_s());
    scratch.init_step = (uint8_t)step;
    scratch.err = (int16_t)CLAMP(err, INT16_MIN, INT16_MAX);
    scratch.log_len = (uint16_t)crash_log_snapshot(scratch.log, sizeof(scratch.log));
    rc = block_fill(CRASH_SLOT_FAILURE, &scratch);
    if (rc == 0) {
        rc = save(CRASH_SLOT_FAILURE, blocks[CRASH_SLOT_FAILURE].bytes,
                  blocks[CRASH_SLOT_FAILURE].len);
    }
    if (rc == 0) {
        block_clear(CRASH_SLOT_FAILURE);
    }
    k_mutex_unlock(&lock);
    if (rc != 0) {
        LOG_WRN("Failure report not saved (err %d), kept in RAM", rc);
    }
    return rc;
}

int crash_report_read(crash_slot_e slot, uint8_t *buf, size_t cap, size_t *len)
{
    int rc;

    if (slot >= CRASH_SLOT_COUNT) {
        return -EINVAL;
    }
    k_mutex_lock(&lock, K_FOREVER);
    const bool ram_first = slot == CRASH_SLOT_FAILURE;

    if (ram_first && block_valid(slot)) {
        rc = blocks[slot].len <= cap ? 0 : -EMSGSIZE;
        if (rc == 0) {
            memcpy(buf, blocks[slot].bytes, blocks[slot].len);
            *len = blocks[slot].len;
        }
    } else {
        rc = load(slot, buf, cap, len);
        if (rc == -ENOENT && block_valid(slot)) {
            rc = blocks[slot].len <= cap ? 0 : -EMSGSIZE;
            if (rc == 0) {
                memcpy(buf, blocks[slot].bytes, blocks[slot].len);
                *len = blocks[slot].len;
            }
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

int crash_clear(void)
{
    int rc = 0;

    k_mutex_lock(&lock, K_FOREVER);
    for (int slot = 0; slot < CRASH_SLOT_COUNT && rc == 0; slot++) {
        rc = settings_delete(keys[slot]) ? -EIO : 0;
        if (rc == 0) {
            block_clear((crash_slot_e)slot);
        }
    }
    k_mutex_unlock(&lock);
    return rc;
}

#ifdef CONFIG_BENCH_HOOKS
void crash_bench_trigger(crash_trigger_e trigger)
{
    switch (trigger) {
        case CRASH_TRIGGER_PANIC:
            k_panic();
            break;
        case CRASH_TRIGGER_FAULT:
            (void)*(volatile uint32_t *)BUS_FAULT_ADDR;
            break;
        case CRASH_TRIGGER_ASSERT:
            __ASSERT(trigger != CRASH_TRIGGER_ASSERT, "bench assert from hs crash test");
            break;
        case CRASH_TRIGGER_COUNT:
            break;
    }
}
#endif

#ifdef CONFIG_CRASH_TEST_WRITE_FAULT
void crash_test_fail_writes(uint32_t n)
{
    k_mutex_lock(&lock, K_FOREVER);
    write_fault_left = n;
    k_mutex_unlock(&lock);
}
#endif

#ifdef CONFIG_CRASH_TEST_CORRUPT_BLOCK
void crash_test_corrupt_block(crash_slot_e slot)
{
    k_mutex_lock(&lock, K_FOREVER);
    if (block_valid(slot)) {
        blocks[slot].bytes[blocks[slot].len - 1] ^= 0xFFu;
    }
    k_mutex_unlock(&lock);
}
#endif

#ifdef CONFIG_SHELL
#include "common/enum_to_string.h"

#include <stdlib.h>

#include <zephyr/shell/shell.h>

#define HEX_CHUNK_LEN 32

static const char *slot_name(crash_slot_e slot)
{
    switch (slot) {
        case CRASH_SLOT_CRASH:
            return "crash";
        case CRASH_SLOT_FAILURE:
            return "failure";
        case CRASH_SLOT_COUNT:
            break;
    }
    return "?";
}

static void print_hex(const struct shell *sh, const uint8_t *bytes, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        shell_fprintf_normal(sh, "%02x", bytes[i]);
    }
}

static void print_report(const struct shell *sh, crash_slot_e slot, const struct crash_report *r)
{
    shell_print(sh, "%s: %s", slot_name(slot), crash_kind_to_string((crash_kind_e)r->kind));
    if (slot == CRASH_SLOT_CRASH) {
        shell_print(sh, "  later crashes %u, latest %s", r->later_crashes,
                    crash_kind_to_string((crash_kind_e)r->latest_kind));
    }
    if (r->uptime_s != 0) {
        shell_print(sh, "  uptime %u s", r->uptime_s);
    }
    shell_print(sh, "  git %.*s", (int)sizeof(r->git_version), (const char *)r->git_version);
    shell_fprintf_normal(sh, "  build id ");
    print_hex(sh, r->build_id, sizeof(r->build_id));
    shell_print(sh, "");
    if (r->kind == CRASH_KIND_FATAL_ERROR) {
        shell_print(sh, "  reason %u, thread %.*s", r->fatal_reason, (int)sizeof(r->thread),
                    (const char *)r->thread);
        shell_print(sh, "  pc 0x%08x lr 0x%08x xpsr 0x%08x sp 0x%08x", r->pc, r->lr, r->xpsr,
                    r->sp);
        shell_fprintf_normal(sh, "  stack ");
        print_hex(sh, r->stack, sizeof(r->stack));
        shell_print(sh, "");
    }
    if (slot == CRASH_SLOT_FAILURE) {
        shell_print(sh, "  init step %s, err %d",
                    crash_init_step_to_string((crash_init_step_e)r->init_step), r->err);
    }
    shell_print(sh, "  log (%u bytes):", r->log_len);
    shell_fprintf_normal(sh, "%.*s", (int)r->log_len, (const char *)r->log);
    shell_print(sh, "");
}

static int read_slot(crash_slot_e slot, size_t *len)
{
    return crash_report_read(slot, io_buf, sizeof(io_buf), len);
}

static int cmd_show(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);
    k_mutex_lock(&lock, K_FOREVER);
    for (int slot = 0; slot < CRASH_SLOT_COUNT; slot++) {
        size_t len;
        int rc = read_slot((crash_slot_e)slot, &len);

        if (rc == 0) {
            rc = crash_report_decode(io_buf, len, &scratch);
        }
        if (rc == -ENOENT) {
            shell_print(sh, "%s: none", slot_name((crash_slot_e)slot));
        } else if (rc != 0) {
            shell_print(sh, "%s: unreadable (err %d)", slot_name((crash_slot_e)slot), rc);
        } else {
            print_report(sh, (crash_slot_e)slot, &scratch);
        }
    }
    k_mutex_unlock(&lock);
    return 0;
}

static int cmd_dump(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);
    k_mutex_lock(&lock, K_FOREVER);
    for (int slot = 0; slot < CRASH_SLOT_COUNT; slot++) {
        size_t len;
        const int rc = read_slot((crash_slot_e)slot, &len);

        if (rc == -ENOENT) {
            shell_print(sh, "%s none", slot_name((crash_slot_e)slot));
        } else if (rc != 0) {
            shell_print(sh, "%s error %d", slot_name((crash_slot_e)slot), rc);
        } else {
            shell_fprintf_normal(sh, "%s ", slot_name((crash_slot_e)slot));
            for (size_t off = 0; off < len; off += HEX_CHUNK_LEN) {
                print_hex(sh, &io_buf[off], MIN((size_t)HEX_CHUNK_LEN, len - off));
            }
            shell_print(sh, "");
        }
    }
    k_mutex_unlock(&lock);
    return 0;
}

static int cmd_clear(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);
    const int rc = crash_clear();

    if (rc != 0) {
        shell_error(sh, "clear failed (err %d)", rc);
    }
    return rc;
}

#ifdef CONFIG_BENCH_HOOKS
static const char *trigger_name(crash_trigger_e trigger)
{
    switch (trigger) {
        case CRASH_TRIGGER_PANIC:
            return "panic";
        case CRASH_TRIGGER_FAULT:
            return "fault";
        case CRASH_TRIGGER_ASSERT:
            return "assert";
        case CRASH_TRIGGER_COUNT:
            break;
    }
    return "?";
}

static int cmd_test(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    for (int t = 0; t < CRASH_TRIGGER_COUNT; t++) {
        if (strcmp(argv[1], trigger_name((crash_trigger_e)t)) == 0) {
            shell_print(sh, "crash test %s", argv[1]);
            crash_bench_trigger((crash_trigger_e)t);
            return 0;
        }
    }
    shell_error(sh, "usage: hs crash test <panic|fault|assert>");
    return -EINVAL;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub, SHELL_CMD(show, NULL, "Show the reports", cmd_show),
                               SHELL_CMD(dump, NULL, "Print the reports as hex", cmd_dump),
                               SHELL_CMD(clear, NULL, "Delete the reports", cmd_clear),
                               SHELL_CMD_ARG(test, NULL, "<panic|fault|assert>", cmd_test, 2, 0),
                               SHELL_SUBCMD_SET_END);
#else
SHELL_STATIC_SUBCMD_SET_CREATE(sub, SHELL_CMD(show, NULL, "Show the reports", cmd_show),
                               SHELL_CMD(dump, NULL, "Print the reports as hex", cmd_dump),
                               SHELL_CMD(clear, NULL, "Delete the reports", cmd_clear),
                               SHELL_SUBCMD_SET_END);
#endif
SHELL_SUBCMD_ADD((hs), crash, &sub, "Crash report and Failure report", NULL, 1, 0);
#endif
