#ifndef CRASH_REPORT_H
#define CRASH_REPORT_H

#include <stddef.h>
#include <stdint.h>

#define CRASH_REPORT_VERSION  1
#define CRASH_REPORT_LOG_LEN  1024
#define CRASH_REPORT_CRC_INIT 0x00000000u

#define CRASH_REPORT_FIELDS(X)                                                                     \
    X(version, u8, 1)                                                                              \
    X(kind, u8, 1)                                                                                 \
    X(later_crashes, u16, 1)                                                                       \
    X(latest_kind, u8, 1)                                                                          \
    X(fatal_reason, u8, 1)                                                                         \
    X(init_step, u8, 1)                                                                            \
    X(err, i16, 1)                                                                                 \
    X(uptime_s, u32, 1)                                                                            \
    X(pc, u32, 1)                                                                                  \
    X(lr, u32, 1)                                                                                  \
    X(xpsr, u32, 1)                                                                                \
    X(sp, u32, 1)                                                                                  \
    X(build_id, bytes, 20)                                                                         \
    X(git_version, bytes, 32)                                                                      \
    X(thread, bytes, 16)                                                                           \
    X(stack, bytes, 64)                                                                            \
    X(log_len, u16, 1)

#define CRASH_REPORT_WIRE_SIZE_u8(n)    1
#define CRASH_REPORT_WIRE_SIZE_u16(n)   2
#define CRASH_REPORT_WIRE_SIZE_i16(n)   2
#define CRASH_REPORT_WIRE_SIZE_u32(n)   4
#define CRASH_REPORT_WIRE_SIZE_bytes(n) (n)

#define CRASH_REPORT_MEMBER_u8(name, n)    uint8_t name;
#define CRASH_REPORT_MEMBER_u16(name, n)   uint16_t name;
#define CRASH_REPORT_MEMBER_i16(name, n)   int16_t name;
#define CRASH_REPORT_MEMBER_u32(name, n)   uint32_t name;
#define CRASH_REPORT_MEMBER_bytes(name, n) uint8_t name[n];

#define CRASH_REPORT_FIELD_SIZE(name, type, n)   +CRASH_REPORT_WIRE_SIZE_##type(n)
#define CRASH_REPORT_FIELD_MEMBER(name, type, n) CRASH_REPORT_MEMBER_##type(name, n)

#define CRASH_REPORT_FIXED_SIZE (0 CRASH_REPORT_FIELDS(CRASH_REPORT_FIELD_SIZE))
#define CRASH_REPORT_CRC_SIZE   4
#define CRASH_REPORT_MIN_LEN    (CRASH_REPORT_FIXED_SIZE + CRASH_REPORT_CRC_SIZE)
#define CRASH_REPORT_MAX_LEN    (CRASH_REPORT_MIN_LEN + CRASH_REPORT_LOG_LEN)

typedef enum {
    CRASH_KIND_NONE = 0,
    CRASH_KIND_FATAL_ERROR = 1,
    CRASH_KIND_WATCHDOG = 2,
    CRASH_KIND_LOCKUP = 3,
    CRASH_KIND_SENSOR_FAULT = 4,
    CRASH_KIND_WRITE_ERROR = 5,
    CRASH_KIND_INIT_FAIL = 6,
    CRASH_KIND_COUNT,
} crash_kind_e;

typedef enum {
    CRASH_INIT_STEP_NONE = 0,
    CRASH_INIT_STEP_SAFETY = 1,
    CRASH_INIT_STEP_RECORD = 2,
    CRASH_INIT_STEP_BLE = 3,
    CRASH_INIT_STEP_SENSOR = 4,
    CRASH_INIT_STEP_AFE = 5,
    CRASH_INIT_STEP_COUNT,
} crash_init_step_e;

struct crash_report {
    CRASH_REPORT_FIELDS(CRASH_REPORT_FIELD_MEMBER)
    uint8_t log[CRASH_REPORT_LOG_LEN];
};

int crash_report_encode(const struct crash_report *report, uint8_t *out, size_t cap, size_t *len);

int crash_report_decode(const uint8_t *buf, size_t len, struct crash_report *report);

int crash_report_note_later(uint8_t *buf, size_t len, crash_kind_e latest);

#endif
