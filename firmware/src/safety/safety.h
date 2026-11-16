#ifndef SAFETY_H
#define SAFETY_H

#include <stdbool.h>
#include <stdint.h>

/** @brief Battery level. */
typedef enum {
    BATTERY_LEVEL_OK,
    BATTERY_LEVEL_LOW,
    BATTERY_LEVEL_CRITICAL,
} battery_level_e;

#ifdef CONFIG_BENCH_HOOKS
/**
 * @brief Set a fixed battery voltage, or return to the hardware reading. This is a bench hook.
 *
 * The hook exists only when CONFIG_BENCH_HOOKS is on (prj_bench.conf and the test suites). A
 * fixed voltage can bypass the battery lockout. The function checks the battery again at once.
 *
 * @param[in] mv  Voltage in mV to use. A negative value means use the ADC.
 */
void safety_set_batt_override(int mv);

/**
 * @brief Set a fixed VBUS state, or return to the hardware reading. This is a bench hook.
 *
 * The hook exists only when CONFIG_BENCH_HOOKS is on (prj_bench.conf and the test suites). A
 * fixed state of 0 bypasses the VBUS lockout.
 *
 * @param[in] v  0 means VBUS is absent. Any positive value means VBUS is present. A negative
 *               value means use the hardware.
 */
void safety_set_vbus_override(int v);
#endif  // CONFIG_BENCH_HOOKS

/**
 * @brief Start the safety functions.
 *
 * The function starts the task watchdog, arms the hardware watchdog fallback, and starts the
 * periodic battery check. The function logs a warning if the watchdog or the battery ADC is not
 * available.
 *
 * A failed task watchdog init does not fail this function, so the battery check and the VBUS
 * lockout keep running. safety_drive_begin() then returns -ENODEV, and the drive is refused
 * (ADR 0001).
 *
 * @retval 0  Always, also when the task watchdog is unavailable.
 */
int safety_init(void);

/**
 * @brief Check if external power is connected.
 *
 * @return true while VBUS or charger power is present.
 */
bool safety_vbus_present(void);

/**
 * @brief Check if a measurement is safe.
 *
 * A measurement is not safe while the device is charging.
 *
 * @retval 0       The measurement can start.
 * @retval -EPERM  The device is charging and CONFIG_BENCH_ALLOW_USB is off.
 */
int safety_check(void);

/**
 * @brief Start the drive watchdog.
 *
 * The function adds a task watchdog channel of DRIVE_WDT_MS. If the channel is already added,
 * the function feeds it. Do not turn on the drive when the function fails. On a failure the
 * function holds no channel, and safety_drive_end() does nothing.
 *
 * @retval 0        The drive watchdog runs.
 * @retval -ENODEV  The task watchdog init in safety_init() failed.
 * @retval <0       Another negative errno: the error from task_wdt_add(), for example -ENOMEM
 *                  when no channel is free.
 */
int safety_drive_begin(void);

/**
 * @brief Feed the drive watchdog.
 *
 * Call this at least every DRIVE_WDT_MS.
 */
void safety_drive_feed(void);

/**
 * @brief Stop the drive watchdog.
 */
void safety_drive_end(void);

/**
 * @brief Check the cause of the last reset.
 *
 * @return true if the watchdog caused the last reset.
 */
bool safety_reset_was_watchdog(void);

/**
 * @brief Get the last battery voltage.
 *
 * @return Battery voltage in mV. A negative value means the voltage is not known.
 */
int battery_mv(void);

/**
 * @brief Get the battery level.
 *
 * @return The current battery level.
 */
battery_level_e battery_level(void);

/**
 * @brief Check if the voltage is high enough to leave SHUTDOWN.
 *
 * @return true if the voltage is at or above the critical threshold plus the margin, or if the
 *         voltage is not known.
 */
bool battery_above_margin(void);

#endif  // SAFETY_H
