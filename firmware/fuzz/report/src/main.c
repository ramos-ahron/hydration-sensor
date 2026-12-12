#include "crash/crash_report.h"

#include <errno.h>
#include <nsi_cpu_if.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>

#define FUZZ_LOG_LEN_OFF   (CRASH_REPORT_FIXED_SIZE - 2)
#define FUZZ_VERSION_OFF   0
#define FUZZ_KIND_OFF      1
#define FUZZ_LATER_OFF     2
#define FUZZ_LATEST_OFF    4
#define FUZZ_INIT_STEP_OFF 6

NATIVE_SIMULATOR_IF int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static struct crash_report report;
static uint8_t out[CRASH_REPORT_MAX_LEN];
static uint8_t sealed[CRASH_REPORT_MAX_LEN];

static void require(bool holds)
{
    if (!holds) {
        __builtin_trap();
    }
}

static void seal_crc(uint8_t *buf, size_t len)
{
    sys_put_le32(crc32_ieee(buf, len - CRASH_REPORT_CRC_SIZE), &buf[len - CRASH_REPORT_CRC_SIZE]);
}

static void check_decode(const uint8_t *data, size_t size)
{
    size_t len;
    const int err = crash_report_decode(data, size, &report);

    if (err != 0) {
        require(err == -EMSGSIZE || err == -EBADMSG || err == -ENOTSUP || err == -EINVAL);
        return;
    }
    require(report.log_len <= CRASH_REPORT_LOG_LEN);
    require(crash_report_encode(&report, out, sizeof(out), &len) == 0);
    require(len == size);
    require(memcmp(out, data, size) == 0);
}

static void check_note_later(const uint8_t *data, size_t size)
{
    const uint16_t later = sys_get_le16(&data[FUZZ_LATER_OFF]);
    const crash_kind_e latest = (crash_kind_e)(1 + data[FUZZ_LATEST_OFF] % (CRASH_KIND_COUNT - 1));

    memcpy(out, data, size);
    require(crash_report_note_later(out, size, latest) == 0);
    require(crash_report_decode(out, size, &report) == 0);
    require(report.later_crashes == (later == UINT16_MAX ? UINT16_MAX : later + 1));
    require(report.latest_kind == latest);
}

static void check_sealed(const uint8_t *data, size_t size)
{
    const size_t log_len = MIN(size, (size_t)CRASH_REPORT_LOG_LEN);
    const size_t len = CRASH_REPORT_MIN_LEN + log_len;

    memset(sealed, 0, sizeof(sealed));
    memcpy(sealed, data, MIN(size, len - CRASH_REPORT_CRC_SIZE));
    sealed[FUZZ_VERSION_OFF] = CRASH_REPORT_VERSION;
    sealed[FUZZ_KIND_OFF] = (uint8_t)(1 + sealed[FUZZ_KIND_OFF] % (CRASH_KIND_COUNT - 1));
    sealed[FUZZ_LATEST_OFF] = (uint8_t)(sealed[FUZZ_LATEST_OFF] % CRASH_KIND_COUNT);
    sealed[FUZZ_INIT_STEP_OFF] = (uint8_t)(sealed[FUZZ_INIT_STEP_OFF] % CRASH_INIT_STEP_COUNT);
    sys_put_le16((uint16_t)log_len, &sealed[FUZZ_LOG_LEN_OFF]);
    seal_crc(sealed, len);
    require(crash_report_decode(sealed, len, &report) == 0);
    check_decode(sealed, len);
    check_note_later(sealed, len);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    check_decode(data, size);
    check_sealed(data, size);
    return 0;
}
