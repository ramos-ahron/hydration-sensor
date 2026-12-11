#include "crash/crash.h"
#include "crash/crash_log.h"
#include "crash/crash_report.h"
#include "storage/record.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>

#define GOLDEN_LOG       "ab\n"
#define GOLDEN_LOG_LEN   3
#define GOLDEN_LEN       170
#define LINE_LEN         10
#define LINES            200
#define BOND_KEY         "bt_crt/keys/c0ffeec0ffee0"
#define BOND_LEN         80
#define RECORD_LEN       18
#define RECORD_WRAP      16
#define PC_FIRST         0x0000A4F3u
#define PC_SECOND        0x0000B000u
#define CRASH_SUITE_MARK "crash suite marker 42"
#define CRASH_KEY        CONFIG_CRASH_REPORT_SETTINGS_ROOT "/crash"
#define FRAME_ADDR       0x20001000u
#define XPSR_PADDED      0x61000200u
#define XPSR_UNPADDED    0x61000000u

LOG_MODULE_REGISTER(crash_test, LOG_LEVEL_INF);

static const uint8_t golden[GOLDEN_LEN] = {
    0x01, 0x01, 0x02, 0x01, 0x02, 0x04, 0x00, 0xfb, 0xff, 0x04, 0x03, 0x02, 0x01, 0xf3, 0xa4, 0x00,
    0x00, 0x01, 0xa5, 0x00, 0x00, 0x00, 0x00, 0x00, 0x61, 0x00, 0x10, 0x00, 0x20, 0x00, 0x01, 0x02,
    0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12,
    0x13, 0x76, 0x31, 0x2e, 0x30, 0x2d, 0x33, 0x2d, 0x67, 0x61, 0x62, 0x63, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x70, 0x69, 0x70, 0x65, 0x6c, 0x69, 0x6e, 0x65, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae,
    0xaf, 0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe,
    0xbf, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce,
    0xcf, 0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde,
    0xdf, 0x03, 0x00, 0x61, 0x62, 0x0a, 0x3b, 0x80, 0x1a, 0x2d,
};

static struct crash_report report;
static struct crash_log_ring test_ring;
static uint8_t buf[CRASH_REPORT_MAX_LEN];
static uint8_t copy[CRASH_LOG_RING_LEN];
static uint8_t big[CRASH_REPORT_MAX_LEN + 1];

static void golden_report(struct crash_report *r)
{
    static const uint32_t regs[] = { 0x0000A4F3u, 0x0000A501u, 0x61000000u, 0x20001000u };

    memset(r, 0, sizeof(*r));
    r->version = CRASH_REPORT_VERSION;
    r->kind = CRASH_KIND_FATAL_ERROR;
    r->later_crashes = 0x0102;
    r->latest_kind = CRASH_KIND_WATCHDOG;
    r->fatal_reason = 4;
    r->init_step = CRASH_INIT_STEP_NONE;
    r->err = -5;
    r->uptime_s = 0x01020304u;
    r->pc = regs[0];
    r->lr = regs[1];
    r->xpsr = regs[2];
    r->sp = regs[3];
    for (size_t i = 0; i < sizeof(r->build_id); i++) {
        r->build_id[i] = (uint8_t)i;
    }
    memcpy(r->git_version, "v1.0-3-gabc", strlen("v1.0-3-gabc"));
    memcpy(r->thread, "pipeline", strlen("pipeline"));
    for (size_t i = 0; i < sizeof(r->stack); i++) {
        r->stack[i] = (uint8_t)(0xA0 + i);
    }
    r->log_len = GOLDEN_LOG_LEN;
    memcpy(r->log, GOLDEN_LOG, GOLDEN_LOG_LEN);
}

static void fix_crc(uint8_t *bytes, size_t len)
{
    sys_put_le32(crc32_ieee(bytes, len - CRASH_REPORT_CRC_SIZE),
                 &bytes[len - CRASH_REPORT_CRC_SIZE]);
}

static void capture(uint32_t pc)
{
    struct crash_cpu cpu = { .pc = pc, .lr = pc + 2, .sp = 0x20002000u };

    memcpy(cpu.thread, "main", strlen("main"));
    crash_capture_fatal(4, &cpu);
    crash_capture_fatal_log();
}

static int read_report(crash_slot_e slot)
{
    size_t len;
    int rc = crash_report_read(slot, buf, sizeof(buf), &len);

    if (rc == 0) {
        rc = crash_report_decode(buf, len, &report);
    }
    return rc;
}

static void put_lines(struct crash_log_ring *ring, int from, int count)
{
    char line[sizeof("line -2147483648\n")];

    for (int i = from; i < from + count; i++) {
        snprintf(line, sizeof(line), "line %04d\n", i);
        crash_log_ring_put(ring, (const uint8_t *)line, LINE_LEN);
    }
}

static void *setup(void)
{
    zassert_ok(record_init(), "record_init failed");
    return NULL;
}

static void before(void *f)
{
    ARG_UNUSED(f);
    crash_test_fail_writes(0);
    zassert_ok(crash_init(0), "crash_init before the test failed");
    zassert_ok(crash_clear(), "crash_clear before the test failed");
    crash_log_ring_reset(&test_ring);
}

static void after_all(void *f)
{
    ARG_UNUSED(f);
    zassert_ok(crash_clear(), "crash_clear after the suite failed");
    zassert_ok(record_clear(), "record_clear after the suite failed");
    zassert_ok(settings_delete(CONFIG_RECORD_SETTINGS_ROOT "/meta"), "meta delete failed");
    zassert_ok(settings_delete(BOND_KEY), "bond delete failed");
}

ZTEST_SUITE(crash, NULL, setup, before, NULL, after_all);

ZTEST(crash, test_report_encodes_to_the_golden_bytes)
{
    size_t len;
    int rc;

    golden_report(&report);
    rc = crash_report_encode(&report, buf, sizeof(buf), &len);
    zassert_ok(rc, "encode of the golden report returned %d", rc);
    zassert_equal(len, GOLDEN_LEN, "encoded %zu bytes, want %d", len, GOLDEN_LEN);
    for (size_t i = 0; i < GOLDEN_LEN; i++) {
        zassert_equal(buf[i], golden[i], "byte %zu is 0x%02x, want 0x%02x", i, buf[i], golden[i]);
    }

    rc = crash_report_decode(golden, sizeof(golden), &report);
    zassert_ok(rc, "decode of the golden bytes returned %d", rc);
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x, want 0x%08x", report.pc, PC_FIRST);
    zassert_equal(report.err, -5, "err %d, want -5", report.err);
    zassert_equal(report.later_crashes, 0x0102, "later_crashes 0x%x, want 0x102",
                  report.later_crashes);
    zassert_mem_equal(report.log, GOLDEN_LOG, GOLDEN_LOG_LEN, "log is not \"ab\\n\"");
}

ZTEST(crash, test_report_decode_rejects_bad_crc_length_version_kind)
{
    static const struct {
        const char *what;
        size_t off;
        uint8_t value;
        int want;
    } cases[] = {
        { "version 2", 0, 2, -ENOTSUP },
        { "kind NONE", 1, CRASH_KIND_NONE, -EINVAL },
        { "kind past the last", 1, CRASH_KIND_COUNT, -EINVAL },
        { "latest kind past the last", 4, CRASH_KIND_COUNT, -EINVAL },
        { "init step past the last", 6, CRASH_INIT_STEP_COUNT, -EINVAL },
        { "log_len one more than the bytes", CRASH_REPORT_FIXED_SIZE - 2, GOLDEN_LOG_LEN + 1,
          -EMSGSIZE },
    };
    size_t len;
    int rc;

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        memcpy(buf, golden, sizeof(golden));
        buf[cases[i].off] = cases[i].value;
        fix_crc(buf, sizeof(golden));
        rc = crash_report_decode(buf, sizeof(golden), &report);
        zassert_equal(rc, cases[i].want, "%s: decode returned %d, want %d", cases[i].what, rc,
                      cases[i].want);
    }

    memcpy(buf, golden, sizeof(golden));
    buf[sizeof(golden) - 1] ^= 0x01;
    rc = crash_report_decode(buf, sizeof(golden), &report);
    zassert_equal(rc, -EBADMSG, "one CRC bit flipped: decode returned %d, want -EBADMSG", rc);

    rc = crash_report_decode(golden, CRASH_REPORT_MIN_LEN - 1, &report);
    zassert_equal(rc, -EMSGSIZE, "%d bytes: decode returned %d, want -EMSGSIZE",
                  CRASH_REPORT_MIN_LEN - 1, rc);

    golden_report(&report);
    rc = crash_report_encode(&report, buf, GOLDEN_LEN - 1, &len);
    zassert_equal(rc, -EMSGSIZE, "encode into %d bytes returned %d, want -EMSGSIZE", GOLDEN_LEN - 1,
                  rc);
    report.log_len = CRASH_REPORT_LOG_LEN + 1;
    rc = crash_report_encode(&report, buf, sizeof(buf), &len);
    zassert_equal(rc, -EINVAL, "encode with log_len %d returned %d, want -EINVAL",
                  CRASH_REPORT_LOG_LEN + 1, rc);
}

ZTEST(crash, test_log_ring_keeps_the_newest_whole_lines_when_it_wraps)
{
    size_t n;

    put_lines(&test_ring, 0, LINES);
    n = crash_log_ring_copy(&test_ring, copy, sizeof(copy));
    zassert_equal(n, 1020, "copied %zu bytes of 2000 into a 1024-byte ring, want 1020", n);
    zassert_mem_equal(copy, "line 0098\n", LINE_LEN, "first line is \"%.9s\", want line 0098",
                      copy);
    zassert_mem_equal(&copy[n - LINE_LEN], "line 0199\n", LINE_LEN, "last line is not line 0199");

    n = crash_log_ring_copy(&test_ring, copy, 25);
    zassert_equal(n, 20, "copied %zu bytes into 25, want the 2 newest whole lines (20)", n);
    zassert_mem_equal(copy, "line 0198\nline 0199\n", 20, "the 2 newest lines are wrong");
}

ZTEST(crash, test_log_ring_empty_copies_nothing)
{
    size_t n = crash_log_ring_copy(&test_ring, copy, sizeof(copy));

    zassert_equal(n, 0, "an empty ring copied %zu bytes, want 0", n);

    crash_log_ring_put(&test_ring, (const uint8_t *)"a\nb\n", 4);
    n = crash_log_ring_copy(&test_ring, copy, sizeof(copy));
    zassert_equal(n, 4, "a ring with 4 bytes copied %zu, want 4", n);
    zassert_mem_equal(copy, "a\nb\n", 4, "the ring did not keep its first line");

    test_ring.magic = 0;
    zassert_false(crash_log_ring_is_valid(&test_ring), "a ring with no magic is valid");
    crash_log_ring_reset(&test_ring);
    zassert_true(crash_log_ring_is_valid(&test_ring), "a reset ring is not valid");
    zassert_equal(crash_log_ring_copy(&test_ring, copy, sizeof(copy)), 0,
                  "a reset ring is not empty");
}

ZTEST(crash, test_log_lines_reach_the_ring)
{
    size_t n;

    LOG_ERR(CRASH_SUITE_MARK);
    n = crash_log_snapshot(copy, sizeof(copy) - 1);
    copy[n] = '\0';
    zassert_not_null(strstr((const char *)copy, CRASH_SUITE_MARK),
                     "the log ring (%zu bytes) does not hold \"" CRASH_SUITE_MARK "\"", n);
}

ZTEST(crash, test_boot_copies_the_crash_block_to_flash_and_clears_it)
{
    int rc;

    LOG_ERR(CRASH_SUITE_MARK);
    capture(PC_FIRST);
    rc = crash_init(RESET_SOFTWARE);
    zassert_ok(rc, "crash_init after a capture returned %d", rc);
    rc = read_report(CRASH_SLOT_CRASH);
    zassert_ok(rc, "read of the Crash report returned %d", rc);
    zassert_equal(report.kind, CRASH_KIND_FATAL_ERROR, "kind %u, want FATAL_ERROR", report.kind);
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x, want 0x%08x", report.pc, PC_FIRST);
    zassert_equal(report.fatal_reason, 4, "reason %u, want 4", report.fatal_reason);
    zassert_mem_equal(report.thread, "main", 5, "thread is not \"main\"");
    zassert_equal(report.later_crashes, 0, "later_crashes %u, want 0", report.later_crashes);
    report.log[MIN(report.log_len, CRASH_REPORT_LOG_LEN - 1)] = '\0';
    zassert_not_null(strstr((const char *)report.log, CRASH_SUITE_MARK),
                     "the Crash report log does not hold the last log line");

    rc = crash_init(0);
    zassert_ok(rc, "a second crash_init returned %d", rc);
    zassert_ok(read_report(CRASH_SLOT_CRASH), "read after the second init failed");
    zassert_equal(report.later_crashes, 0,
                  "later_crashes %u after a boot with no crash, want 0: the RAM block was not "
                  "cleared",
                  report.later_crashes);
}

ZTEST(crash, test_second_crash_keeps_the_first_report_and_counts)
{
    capture(PC_FIRST);
    zassert_ok(crash_init(RESET_SOFTWARE), "first crash: crash_init failed");
    capture(PC_SECOND);
    zassert_ok(crash_init(RESET_SOFTWARE), "second crash: crash_init failed");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "read failed");
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x, want the first crash 0x%08x", report.pc,
                  PC_FIRST);
    zassert_equal(report.later_crashes, 1, "later_crashes %u, want 1", report.later_crashes);
    zassert_equal(report.latest_kind, CRASH_KIND_FATAL_ERROR, "latest kind %u, want FATAL_ERROR",
                  report.latest_kind);

    zassert_ok(crash_init(RESET_WATCHDOG), "watchdog reset: crash_init failed");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "read failed");
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x after a watchdog reset, want 0x%08x", report.pc,
                  PC_FIRST);
    zassert_equal(report.later_crashes, 2, "later_crashes %u, want 2", report.later_crashes);
    zassert_equal(report.latest_kind, CRASH_KIND_WATCHDOG, "latest kind %u, want WATCHDOG",
                  report.latest_kind);
}

ZTEST(crash, test_clear_deletes_the_report_and_the_counter)
{
    capture(PC_FIRST);
    zassert_ok(crash_init(RESET_SOFTWARE), "crash_init failed");
    zassert_ok(crash_failure_record(CRASH_KIND_SENSOR_FAULT, CRASH_INIT_STEP_NONE, 0),
               "Failure report not saved");
    zassert_ok(crash_clear(), "crash_clear failed");
    zassert_equal(read_report(CRASH_SLOT_CRASH), -ENOENT, "a Crash report is left after clear");
    zassert_equal(read_report(CRASH_SLOT_FAILURE), -ENOENT, "a Failure report is left after clear");

    capture(PC_SECOND);
    zassert_ok(crash_init(RESET_SOFTWARE), "crash_init after clear failed");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "read failed");
    zassert_equal(report.pc, PC_SECOND, "pc 0x%08x, want the crash after clear 0x%08x", report.pc,
                  PC_SECOND);
    zassert_equal(report.later_crashes, 0, "later_crashes %u after clear, want 0",
                  report.later_crashes);
}

ZTEST(crash, test_watchdog_reset_without_block_records_the_reason_and_the_log)
{
    static const struct {
        uint32_t cause;
        crash_kind_e kind;
    } cases[] = {
        { RESET_WATCHDOG, CRASH_KIND_WATCHDOG },
        { RESET_CPU_LOCKUP, CRASH_KIND_LOCKUP },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        zassert_ok(crash_clear(), "clear failed");
        LOG_ERR(CRASH_SUITE_MARK);
        zassert_ok(crash_init(cases[i].cause), "cause 0x%x: crash_init failed", cases[i].cause);
        zassert_ok(read_report(CRASH_SLOT_CRASH), "cause 0x%x: no Crash report", cases[i].cause);
        zassert_equal(report.kind, cases[i].kind, "cause 0x%x: kind %u, want %d", cases[i].cause,
                      report.kind, cases[i].kind);
        zassert_equal(report.pc, 0, "cause 0x%x: pc 0x%08x, want 0", cases[i].cause, report.pc);
        report.log[MIN(report.log_len, CRASH_REPORT_LOG_LEN - 1)] = '\0';
        zassert_not_null(strstr((const char *)report.log, CRASH_SUITE_MARK),
                         "cause 0x%x: the report log does not hold the last log line",
                         cases[i].cause);
    }

    zassert_ok(crash_clear(), "clear failed");
    zassert_ok(crash_init(RESET_PIN | RESET_POR), "pin reset: crash_init failed");
    zassert_equal(read_report(CRASH_SLOT_CRASH), -ENOENT, "a pin reset wrote a Crash report");
}

ZTEST(crash, test_bad_crc_block_is_dropped)
{
    capture(PC_FIRST);
    crash_test_corrupt_block(CRASH_SLOT_CRASH);
    zassert_ok(crash_init(RESET_SOFTWARE), "crash_init with a bad block returned an error");
    zassert_equal(read_report(CRASH_SLOT_CRASH), -ENOENT, "a bad block became a Crash report");
    zassert_ok(crash_init(0), "second crash_init failed");
    zassert_equal(read_report(CRASH_SLOT_CRASH), -ENOENT, "the bad block was not dropped");
}

ZTEST(crash, test_failed_copy_keeps_the_block_for_the_next_boot)
{
    int rc;

    capture(PC_FIRST);
    crash_test_fail_writes(1);
    rc = crash_init(RESET_SOFTWARE);
    zassert_equal(rc, -EIO, "crash_init with a failing write returned %d, want -EIO", rc);
    zassert_ok(read_report(CRASH_SLOT_CRASH), "the report in RAM is not readable");
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x from RAM, want 0x%08x", report.pc, PC_FIRST);

    rc = crash_init(0);
    zassert_ok(rc, "the next crash_init returned %d", rc);
    zassert_ok(crash_init(0), "a third crash_init failed");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "no Crash report in flash");
    zassert_equal(report.pc, PC_FIRST, "pc 0x%08x, want 0x%08x", report.pc, PC_FIRST);
    zassert_equal(report.later_crashes, 0, "later_crashes %u, want 0: the block was copied twice",
                  report.later_crashes);
}

ZTEST(crash, test_new_failure_report_overwrites_the_last)
{
    int rc;

    LOG_ERR(CRASH_SUITE_MARK);
    rc = crash_failure_record(CRASH_KIND_SENSOR_FAULT, CRASH_INIT_STEP_NONE, 0);
    zassert_ok(rc, "SENSOR_FAULT: Failure report not saved (%d)", rc);
    zassert_ok(read_report(CRASH_SLOT_FAILURE), "SENSOR_FAULT: read failed");
    zassert_equal(report.kind, CRASH_KIND_SENSOR_FAULT, "kind %u, want SENSOR_FAULT", report.kind);
    report.log[MIN(report.log_len, CRASH_REPORT_LOG_LEN - 1)] = '\0';
    zassert_not_null(strstr((const char *)report.log, CRASH_SUITE_MARK),
                     "the Failure report log does not hold the last log line");

    rc = crash_failure_record(CRASH_KIND_INIT_FAIL, CRASH_INIT_STEP_RECORD, -EIO);
    zassert_ok(rc, "INIT_FAIL: Failure report not saved (%d)", rc);
    zassert_ok(read_report(CRASH_SLOT_FAILURE), "INIT_FAIL: read failed");
    zassert_equal(report.kind, CRASH_KIND_INIT_FAIL, "kind %u, want INIT_FAIL", report.kind);
    zassert_equal(report.init_step, CRASH_INIT_STEP_RECORD, "step %u, want RECORD",
                  report.init_step);
    zassert_equal(report.err, -EIO, "err %d, want %d", report.err, -EIO);

    crash_test_fail_writes(1);
    rc = crash_failure_record(CRASH_KIND_WRITE_ERROR, CRASH_INIT_STEP_NONE, 0);
    zassert_equal(rc, -EIO, "WRITE_ERROR with a failing write returned %d, want -EIO", rc);
    zassert_ok(read_report(CRASH_SLOT_FAILURE), "WRITE_ERROR: the report in RAM is not readable");
    zassert_equal(report.kind, CRASH_KIND_WRITE_ERROR, "kind %u, want the unsaved WRITE_ERROR",
                  report.kind);
    zassert_ok(crash_init(0), "crash_init did not copy the waiting Failure report");
    zassert_ok(read_report(CRASH_SLOT_FAILURE), "read after the copy failed");
    zassert_equal(report.kind, CRASH_KIND_WRITE_ERROR, "kind %u in flash, want WRITE_ERROR",
                  report.kind);

    rc = crash_failure_record(CRASH_KIND_FATAL_ERROR, CRASH_INIT_STEP_NONE, 0);
    zassert_equal(rc, -EINVAL, "a Failure report of kind FATAL_ERROR returned %d, want -EINVAL",
                  rc);
}

ZTEST(crash, test_full_log_a_bond_and_both_reports_fit)
{
    uint8_t rec[RECORD_LEN] = { 0 };
    uint8_t bond[BOND_LEN];
    int rc;

    memset(bond, 0xB0, sizeof(bond));
    zassert_ok(settings_save_one(BOND_KEY, bond, sizeof(bond)), "bond save failed");
    for (int i = 0; i < CONFIG_RECORD_SLOTS + RECORD_WRAP; i++) {
        rec[0] = (uint8_t)i;
        rc = record_put(rec, sizeof(rec), false, NULL);
        zassert_ok(rc, "Record %d of %d did not fit (%d)", i, CONFIG_RECORD_SLOTS + RECORD_WRAP,
                   rc);
    }
    for (int i = 0; i < LINES; i++) {
        LOG_INF("fill line %04d of the log ring", i);
    }
    capture(PC_FIRST);
    rc = crash_init(RESET_SOFTWARE);
    zassert_ok(rc, "the Crash report did not fit (%d)", rc);
    zassert_ok(read_report(CRASH_SLOT_CRASH), "Crash report not readable");
    zassert_true(report.log_len > CRASH_REPORT_LOG_LEN - 2 * 64,
                 "the Crash report log is %u bytes, want a nearly full ring", report.log_len);
    rc = crash_failure_record(CRASH_KIND_SENSOR_FAULT, CRASH_INIT_STEP_NONE, 0);
    zassert_ok(rc, "the Failure report did not fit (%d)", rc);
    for (int i = 0; i < RECORD_WRAP; i++) {
        rc = record_put(rec, sizeof(rec), false, NULL);
        zassert_ok(rc, "Record %d after both reports did not fit (%d)", i, rc);
    }
    zassert_equal(record_count(), CONFIG_RECORD_SLOTS, "the Log holds %u Records, want %d",
                  record_count(), CONFIG_RECORD_SLOTS);
    zassert_ok(read_report(CRASH_SLOT_FAILURE), "Failure report not readable");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "Crash report not readable at the end");
}

ZTEST(crash, test_frame_sp_skips_the_frame_and_the_align_pad)
{
    zassert_equal(crash_frame_sp(FRAME_ADDR, XPSR_UNPADDED), FRAME_ADDR + 32,
                  "sp 0x%08x for an unpadded frame at 0x%08x, want 0x%08x",
                  crash_frame_sp(FRAME_ADDR, XPSR_UNPADDED), FRAME_ADDR, FRAME_ADDR + 32);
    zassert_equal(crash_frame_sp(FRAME_ADDR, XPSR_PADDED), FRAME_ADDR + 36,
                  "sp 0x%08x for a padded frame at 0x%08x, want 0x%08x",
                  crash_frame_sp(FRAME_ADDR, XPSR_PADDED), FRAME_ADDR, FRAME_ADDR + 36);
}

ZTEST(crash, test_unreadable_stored_report_is_not_replaced)
{
    int rc;

    memset(big, 0x5A, sizeof(big));
    zassert_ok(settings_save_one(CRASH_KEY, big, sizeof(big)), "oversize save failed");
    rc = read_report(CRASH_SLOT_CRASH);
    zassert_equal(rc, -EMSGSIZE, "an oversize stored report read as %d, want -EMSGSIZE", rc);
    capture(PC_FIRST);
    rc = crash_init(RESET_SOFTWARE);
    zassert_equal(rc, -EMSGSIZE, "crash_init over an unreadable report returned %d, want -EMSGSIZE",
                  rc);
    rc = read_report(CRASH_SLOT_CRASH);
    zassert_equal(rc, -EMSGSIZE, "the unreadable report was replaced (read returned %d)", rc);
    zassert_ok(settings_delete(CRASH_KEY), "delete of the unreadable report failed");
}

ZTEST(crash, test_bad_crc_failure_block_is_dropped)
{
    int rc;

    crash_test_fail_writes(1);
    rc = crash_failure_record(CRASH_KIND_WRITE_ERROR, CRASH_INIT_STEP_NONE, 0);
    zassert_equal(rc, -EIO, "the failing write returned %d, want -EIO", rc);
    crash_test_corrupt_block(CRASH_SLOT_FAILURE);
    zassert_ok(crash_init(0), "crash_init with a bad Failure block returned an error");
    rc = read_report(CRASH_SLOT_FAILURE);
    zassert_equal(rc, -ENOENT, "a bad Failure block read as %d, want -ENOENT", rc);
}

ZTEST(crash, test_watchdog_report_waits_in_ram_when_the_write_fails)
{
    int rc;

    crash_test_fail_writes(1);
    rc = crash_init(RESET_WATCHDOG);
    zassert_equal(rc, -EIO, "crash_init with a failing write returned %d, want -EIO", rc);
    zassert_ok(crash_init(0), "the next crash_init failed");
    zassert_ok(read_report(CRASH_SLOT_CRASH), "the watchdog report was lost");
    zassert_equal(report.kind, CRASH_KIND_WATCHDOG, "kind %u, want WATCHDOG", report.kind);
}
