#ifndef CRASH_LOG_H
#define CRASH_LOG_H

#include "crash/crash_report.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CRASH_LOG_RING_LEN CRASH_REPORT_LOG_LEN

struct crash_log_ring {
    uint32_t magic;
    uint16_t head;
    uint16_t used;
    uint8_t buf[CRASH_LOG_RING_LEN];
};

void crash_log_ring_reset(struct crash_log_ring *ring);

bool crash_log_ring_is_valid(const struct crash_log_ring *ring);

void crash_log_ring_put(struct crash_log_ring *ring, const uint8_t *data, size_t len);

size_t crash_log_ring_copy(const struct crash_log_ring *ring, uint8_t *out, size_t cap);

size_t crash_log_snapshot(uint8_t *out, size_t cap);

size_t crash_log_snapshot_irq_locked(uint8_t *out, size_t cap);

#endif
