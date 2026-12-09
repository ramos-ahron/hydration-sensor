#include "crash/crash_report.h"

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>

#define PUT_u8(p, v, n)    (*(p) = (v))
#define PUT_u16(p, v, n)   sys_put_le16((v), (p))
#define PUT_i16(p, v, n)   sys_put_le16((uint16_t)(v), (p))
#define PUT_u32(p, v, n)   sys_put_le32((v), (p))
#define PUT_bytes(p, v, n) memcpy((p), (v), (n))

#define GET_u8(p, v, n)    ((v) = *(p))
#define GET_u16(p, v, n)   ((v) = sys_get_le16(p))
#define GET_i16(p, v, n)   ((v) = (int16_t)sys_get_le16(p))
#define GET_u32(p, v, n)   ((v) = sys_get_le32(p))
#define GET_bytes(p, v, n) memcpy((v), (p), (n))

#define VERSION_OFF     0
#define KIND_OFF        1
#define LATER_OFF       2
#define LATEST_KIND_OFF 4
#define INIT_STEP_OFF   6

#define ENCODE_FIELD(name, type, n)                                                                \
    PUT_##type(p, report->name, n);                                                                \
    p += CRASH_REPORT_WIRE_SIZE_##type(n);

#define DECODE_FIELD(name, type, n)                                                                \
    GET_##type(p, report->name, n);                                                                \
    p += CRASH_REPORT_WIRE_SIZE_##type(n);

BUILD_ASSERT(CRASH_REPORT_FIXED_SIZE == 163, "Crash report version 1 has a 163-byte fixed part");
BUILD_ASSERT(CRASH_REPORT_LOG_LEN <= UINT16_MAX, "log_len is a u16 on the wire");

static int check(const uint8_t *buf, size_t len)
{
    uint16_t log_len;

    if (len < CRASH_REPORT_MIN_LEN || len > CRASH_REPORT_MAX_LEN) {
        return -EMSGSIZE;
    }
    log_len = sys_get_le16(&buf[CRASH_REPORT_FIXED_SIZE - CRASH_REPORT_WIRE_SIZE_u16(1)]);
    if (len != CRASH_REPORT_MIN_LEN + (size_t)log_len) {
        return -EMSGSIZE;
    }
    if (crc32_ieee_update(CRASH_REPORT_CRC_INIT, buf, len - CRASH_REPORT_CRC_SIZE)
        != sys_get_le32(&buf[len - CRASH_REPORT_CRC_SIZE])) {
        return -EBADMSG;
    }
    if (buf[VERSION_OFF] != CRASH_REPORT_VERSION) {
        return -ENOTSUP;
    }
    if (buf[KIND_OFF] == CRASH_KIND_NONE
        || buf[KIND_OFF] >= CRASH_KIND_COUNT
        || buf[LATEST_KIND_OFF] >= CRASH_KIND_COUNT
        || buf[INIT_STEP_OFF] >= CRASH_INIT_STEP_COUNT) {
        return -EINVAL;
    }
    return 0;
}

int crash_report_encode(const struct crash_report *report, uint8_t *out, size_t cap, size_t *len)
{
    uint8_t *p = out;
    size_t total;

    if (report->log_len > CRASH_REPORT_LOG_LEN) {
        return -EINVAL;
    }
    total = CRASH_REPORT_MIN_LEN + report->log_len;
    if (cap < total) {
        return -EMSGSIZE;
    }

    CRASH_REPORT_FIELDS(ENCODE_FIELD)

    memcpy(p, report->log, report->log_len);
    p += report->log_len;
    sys_put_le32(crc32_ieee_update(CRASH_REPORT_CRC_INIT, out, (size_t)(p - out)), p);
    *len = total;
    return 0;
}

int crash_report_decode(const uint8_t *buf, size_t len, struct crash_report *report)
{
    const uint8_t *p = buf;
    const int rc = check(buf, len);

    if (rc != 0) {
        return rc;
    }
    memset(report, 0, sizeof(*report));
    CRASH_REPORT_FIELDS(DECODE_FIELD)

    memcpy(report->log, p, report->log_len);
    return 0;
}

int crash_report_note_later(uint8_t *buf, size_t len, crash_kind_e latest)
{
    const int rc = check(buf, len);
    uint16_t later;

    if (rc != 0) {
        return rc;
    }
    if (latest == CRASH_KIND_NONE || latest >= CRASH_KIND_COUNT) {
        return -EINVAL;
    }
    later = sys_get_le16(&buf[LATER_OFF]);
    if (later < UINT16_MAX) {
        later++;
    }
    sys_put_le16(later, &buf[LATER_OFF]);
    buf[LATEST_KIND_OFF] = (uint8_t)latest;
    sys_put_le32(crc32_ieee_update(CRASH_REPORT_CRC_INIT, buf, len - CRASH_REPORT_CRC_SIZE),
                 &buf[len - CRASH_REPORT_CRC_SIZE]);
    return 0;
}
