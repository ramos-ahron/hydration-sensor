#ifndef RECORD_H
#define RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RECORD_MAX_LEN 64

// TODO: Add the uptime to the record and to the BLE packet.

/**
 * @brief Starts the log.
 *
 * The function reads the saved state and adds 1 to the boot counter.
 *
 * @retval 0 on success
 * @retval -EIO the saved state cannot be written
 * @return Another negative error code if the settings subsystem fails.
 */
int record_init(void);

/**
 * @brief Adds a record at the newest position.
 *
 * The function writes the record to its slot first and the metadata second. When the record
 * write succeeds and the metadata write fails, it returns -EIO, but the log has changed. A power
 * cut between the two writes leaves the same state:
 * - In a full log, the oldest ID now serves the new bytes until the next record_put() succeeds,
 *   and record_lost() does not change. In a log that is not full, no ID serves the new bytes.
 * - record_next_id() does not change, so the next record_put() gets the same ID. A record
 *   reported as -EIO can still reach the laptop. When the record bytes hold record_next_id(), as
 *   the packet sequence does, the laptop then sees two different records with the same sequence.
 *
 * @param[in]  rec   Record bytes.
 * @param[in]  len   Size of @p rec in bytes. Must range from 1 to RECORD_MAX_LEN.
 * @param[in]  sent  true if the record is already sent.
 * @param[out] id    Receives the record ID. The ID increases by 1 for each record and wraps
 *                   at 65536.
 *
 * @retval 0 on success
 * @retval -EIO a write failed, or the bench fault of record_inject_fault() is on. If the bench
 *         fault is on or the record write failed, the log does not change. If only the metadata
 *         write failed, see above.
 * @retval -EMSGSIZE @p len is 0 or more than RECORD_MAX_LEN
 */
int record_put(const uint8_t *rec, size_t len, bool sent, uint16_t *id);

/**
 * @brief Gives the ID that the next record gets.
 *
 * Put this ID into the record before you store the record. Only one thread may call
 * record_put().
 *
 * @return ID that the next successful record_put() returns.
 */
uint16_t record_next_id(void);

/**
 * @brief Sets the sent flag on a record.
 *
 * @param[in] id  ID that record_put() returned.
 *
 * @retval 0 on success, or the record is already marked sent
 * @retval -ENOENT the log no longer holds this ID
 * @retval -EIO a read or write failed
 */
int record_mark_sent(uint16_t id);

/**
 * @brief Copies the oldest unsent record at or after @p from. The record stays in the log.
 *
 * The search goes in ring order, from @p from to the newest record, and passes over records
 * that are marked sent. When the log does not hold @p from, because the ring overwrote it, the
 * search starts at the oldest record. When @p from is record_next_id(), nothing is found.
 * The ID counter wraps at 65536, and the search stays correct across the wrap.
 *
 * @param[in]  from  ID of the first record to look at.
 * @param[out] rec   Receives the record. Must hold RECORD_MAX_LEN bytes.
 * @param[out] len   Receives the size of the record in bytes.
 * @param[out] id    Receives the ID of the record found, on success and on -EIO. A caller can
 *                   then search again from @p *id + 1 to step past a record it cannot read.
 *
 * @retval 0 on success
 * @retval -ENOENT no record at or after @p from is unsent, or the log is empty
 * @retval -EIO the read of record @p *id failed. @p rec and @p len do not change.
 */
int record_next_unsent(uint16_t from, uint8_t *rec, size_t *len, uint16_t *id);

/**
 * @brief Copies a record out of the log. The record stays in the log.
 *
 * @param[in]  back  0 is the newest record. 1 is the record before it, and so on.
 * @param[out] rec   Receives the record. Must hold RECORD_MAX_LEN bytes.
 * @param[out] len   Receives the size of the record in bytes.
 * @param[out] id    Receives the record ID. Can be NULL.
 * @param[out] sent  Receives the sent flag. Can be NULL.
 *
 * @retval 0 on success
 * @retval -ENOENT @p back is not less than record_count()
 * @retval -EIO a read failed
 */
int record_store_peek(uint16_t back, uint8_t *rec, size_t *len, uint16_t *id, bool *sent);

/**
 * @brief Counts the records in the log.
 *
 * @return Number of records in the log. The maximum is CONFIG_RECORD_SLOTS.
 */
uint16_t record_count(void);

/**
 * @brief Counts the records in the log that are not marked sent.
 *
 * @return Number of records in the log that are not marked sent.
 */
uint16_t record_unsent(void);

/**
 * @brief Counts the unsent records that a new record replaced.
 *
 * The value is saved across resets. record_clear() sets it to 0.
 *
 * @return Number of unsent records that a new record replaced.
 */
uint32_t record_lost(void);

/**
 * @brief Gives the boot counter.
 *
 * record_init() adds 1 to the boot counter at each start. Use it as the session ID.
 *
 * @return Boot counter.
 */
uint16_t record_session_id(void);

/**
 * @brief Deletes all records and sets the lost counter to 0.
 *
 * The record ID counter and the boot counter do not change.
 *
 * @retval 0 on success
 * @retval -EIO a delete or write failed
 */
int record_clear(void);

#ifdef CONFIG_BENCH_HOOKS
/**
 * @brief Turns the bench fault on or off. This is a bench hook.
 *
 * The hook exists only when CONFIG_BENCH_HOOKS is on (prj_bench.conf and the test suites).
 * While the fault is on, record_put() fails with -EIO.
 *
 * @param[in] on  true to turn the fault on, and false to go back to normal.
 */
void record_inject_fault(bool on);
#endif  // CONFIG_BENCH_HOOKS

#ifdef CONFIG_RECORD_TEST_READ_FAULT
/**
 * @brief Makes the next @p n reads of record @p id fail with -EIO. This is a test hook.
 *
 * The hook exists only in test builds that turn on CONFIG_RECORD_TEST_READ_FAULT
 * (firmware/tests/Kconfig.faults). Every function that reads a record from flash sees the
 * fault: record_next_unsent(), record_store_peek() and record_mark_sent(). A new call replaces
 * the old setting and sets the failed-read count to 0.
 *
 * @param[in] id  ID of the record whose reads fail.
 * @param[in] n   Number of reads that fail. 0 turns the hook off.
 */
void record_test_fail_reads(uint16_t id, uint32_t n);

/**
 * @brief Counts the reads that the test hook failed. This is a test hook.
 *
 * @return Number of reads that failed since the last call to record_test_fail_reads().
 */
uint32_t record_test_failed_reads(void);
#endif  // CONFIG_RECORD_TEST_READ_FAULT

#ifdef CONFIG_RECORD_TEST_META_WRITE_FAULT
/**
 * @brief Makes the next @p n metadata writes fail with -EIO. This is a test hook.
 *
 * The hook exists only in test builds that turn on CONFIG_RECORD_TEST_META_WRITE_FAULT
 * (firmware/tests/Kconfig.faults). Only the metadata write fails. The record slot write in
 * record_put() still goes to flash, so a test can see what a failed metadata write leaves.
 * record_init(), record_put() and record_clear() write the metadata. A new call replaces the old
 * setting.
 *
 * @param[in] n  Number of metadata writes that fail. 0 turns the hook off.
 */
void record_test_fail_meta_writes(uint32_t n);
#endif  // CONFIG_RECORD_TEST_META_WRITE_FAULT

#endif  // RECORD_H
