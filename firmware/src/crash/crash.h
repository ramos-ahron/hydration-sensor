#ifndef CRASH_H
#define CRASH_H

#include "crash/crash_report.h"

#include <stddef.h>
#include <stdint.h>

#define CRASH_STACK_LEN  64
#define CRASH_THREAD_LEN 16

typedef enum {
    CRASH_TRIGGER_PANIC,
    CRASH_TRIGGER_FAULT,
    CRASH_TRIGGER_ASSERT,
    CRASH_TRIGGER_COUNT,
} crash_trigger_e;

typedef enum {
    CRASH_SLOT_CRASH,
    CRASH_SLOT_FAILURE,
    CRASH_SLOT_COUNT,
} crash_slot_e;

struct crash_cpu {
    uint32_t pc;
    uint32_t lr;
    uint32_t xpsr;
    uint32_t sp;
    uint8_t stack[CRASH_STACK_LEN];
    char thread[CRASH_THREAD_LEN];
};

#ifdef CONFIG_CRASH_REPORT

uint32_t crash_frame_sp(uint32_t frame_addr, uint32_t xpsr);

void crash_capture_fatal(unsigned int reason, const struct crash_cpu *cpu);

void crash_capture_fatal_log(void);

int crash_init(uint32_t reset_cause);

int crash_failure_record(crash_kind_e kind, crash_init_step_e step, int err);

int crash_report_read(crash_slot_e slot, uint8_t *buf, size_t cap, size_t *len);

int crash_clear(void);

#else

static inline int crash_init(uint32_t reset_cause)
{
    (void)reset_cause;
    return 0;
}

static inline int crash_failure_record(crash_kind_e kind, crash_init_step_e step, int err)
{
    (void)kind;
    (void)step;
    (void)err;
    return 0;
}

#endif

#if defined(CONFIG_CRASH_REPORT) && defined(CONFIG_BENCH_HOOKS)
void crash_bench_trigger(crash_trigger_e trigger);
#endif

#ifdef CONFIG_CRASH_TEST_WRITE_FAULT
void crash_test_fail_writes(uint32_t n);
#endif

#ifdef CONFIG_CRASH_TEST_CORRUPT_BLOCK
void crash_test_corrupt_block(crash_slot_e slot);
#endif

#endif
