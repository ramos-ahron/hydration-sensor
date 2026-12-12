#ifndef RECORD_H
#define RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RECORD_MAX_LEN 64

int record_init(void);

int record_put(const uint8_t *rec, size_t len, bool sent, uint16_t *id);

uint16_t record_next_id(void);

uint16_t record_oldest_id(void);

int record_mark_sent(uint16_t id);

int record_next_unsent(uint16_t from, uint8_t *rec, size_t *len, uint16_t *id);

int record_peek(uint16_t back, uint8_t *rec, size_t *len, uint16_t *id, bool *sent);

uint16_t record_count(void);

uint16_t record_unsent_count(void);

uint32_t record_lost_count(void);

uint16_t record_session_id(void);

int record_clear(void);

#ifdef CONFIG_BENCH_HOOKS
void record_inject_fault(bool on);
#endif

#ifdef CONFIG_RECORD_TEST_READ_FAULT
void record_test_fail_reads(uint16_t id, uint32_t n);

uint32_t record_test_failed_reads(void);
#endif

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
void record_test_fail_meta_writes(uint32_t n);
#endif

#ifdef CONFIG_RECORD_TEST_MARK_FAULT
void record_test_fail_marks(uint32_t n);
#endif

#endif
