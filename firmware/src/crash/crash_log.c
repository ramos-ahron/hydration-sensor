#include "crash/crash_log.h"

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/linker/section_tags.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_backend_std.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/sys/util.h>

#define CRASH_LOG_RING_MAGIC  0x474F4C48u
#define CRASH_LOG_OUT_BUF_LEN 32
#define CRASH_LOG_FLAGS                                                                            \
    (LOG_OUTPUT_FLAG_LEVEL                                                                         \
     | LOG_OUTPUT_FLAG_TIMESTAMP                                                                   \
     | LOG_OUTPUT_FLAG_FORMAT_TIMESTAMP                                                            \
     | LOG_OUTPUT_FLAG_CRLF_LFONLY)

static struct crash_log_ring log_ring __noinit;
static struct k_spinlock ring_lock;
static uint8_t out_buf[CRASH_LOG_OUT_BUF_LEN];

static int ring_out(uint8_t *data, size_t length, void *ctx);
LOG_OUTPUT_DEFINE(crash_log_output, ring_out, out_buf, sizeof(out_buf));

static int ring_out(uint8_t *data, size_t length, void *ctx)
{
    ARG_UNUSED(ctx);

    K_SPINLOCK(&ring_lock)
    {
        crash_log_ring_put(&log_ring, data, length);
    }
    return (int)length;
}

static void backend_process(const struct log_backend *const backend, union log_msg_generic *msg)
{
    ARG_UNUSED(backend);
    log_output_msg_process(&crash_log_output, &msg->log, CRASH_LOG_FLAGS);
}

static void backend_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
}

static void backend_init(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    K_SPINLOCK(&ring_lock)
    {
        if (!crash_log_ring_is_valid(&log_ring)) {
            crash_log_ring_reset(&log_ring);
        }
    }
}

static const struct log_backend_api backend_api = {
    .process = backend_process,
    .panic = backend_panic,
    .init = backend_init,
};

LOG_BACKEND_DEFINE(crash_log_backend, backend_api, true);

void crash_log_ring_reset(struct crash_log_ring *ring)
{
    ring->magic = CRASH_LOG_RING_MAGIC;
    ring->head = 0;
    ring->used = 0;
}

bool crash_log_ring_is_valid(const struct crash_log_ring *ring)
{
    return ring->magic == CRASH_LOG_RING_MAGIC
           && ring->head < CRASH_LOG_RING_LEN
           && ring->used <= CRASH_LOG_RING_LEN;
}

void crash_log_ring_put(struct crash_log_ring *ring, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        ring->buf[ring->head] = data[i];
        ring->head = (uint16_t)((ring->head + 1U) % CRASH_LOG_RING_LEN);
        if (ring->used < CRASH_LOG_RING_LEN) {
            ring->used++;
        }
    }
}

size_t crash_log_ring_copy(const struct crash_log_ring *ring, uint8_t *out, size_t cap)
{
    const size_t n = MIN((size_t)ring->used, cap);
    const bool cut = n < ring->used || ring->used == CRASH_LOG_RING_LEN;
    size_t start = (ring->head + CRASH_LOG_RING_LEN - n) % CRASH_LOG_RING_LEN;
    size_t skip = 0;

    if (cut) {
        while (skip < n && ring->buf[(start + skip) % CRASH_LOG_RING_LEN] != '\n') {
            skip++;
        }
        skip = MIN(skip + 1U, n);
    }
    start = (start + skip) % CRASH_LOG_RING_LEN;
    for (size_t i = 0; i < n - skip; i++) {
        out[i] = ring->buf[(start + i) % CRASH_LOG_RING_LEN];
    }
    return n - skip;
}

size_t crash_log_snapshot(uint8_t *out, size_t cap)
{
    size_t n = 0;

    K_SPINLOCK(&ring_lock)
    {
        n = crash_log_snapshot_irq_locked(out, cap);
    }
    return n;
}

size_t crash_log_snapshot_irq_locked(uint8_t *out, size_t cap)
{
    if (!crash_log_ring_is_valid(&log_ring)) {
        return 0;
    }
    return crash_log_ring_copy(&log_ring, out, cap);
}
