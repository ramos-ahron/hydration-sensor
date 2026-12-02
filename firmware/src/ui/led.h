#ifndef LED_H
#define LED_H

#include <stdint.h>

/**
 * @brief LED colors.
 */
typedef enum {
    LED_OFF = 0,
    LED_RED = 1,
    LED_GREEN = 2,
    LED_YELLOW = LED_RED | LED_GREEN, /**< Red + green. */
    LED_BLUE = 4,
    LED_MAGENTA = LED_RED | LED_BLUE,           /**< Red + blue. */
    LED_CYAN = LED_GREEN | LED_BLUE,            /**< Green + blue. */
    LED_WHITE = LED_RED | LED_GREEN | LED_BLUE, /**< Red + green + blue. */
} led_color_e;

/**
 * @brief LED blink patterns.
 */
typedef enum {
    LED_PAT_STEADY,
    LED_PAT_SLOW,
    LED_PAT_FAST,
    LED_PAT_TRIPLE,
    LED_PAT_BEAT,
    LED_PAT_COUNT,
} led_pattern_e;

/**
 * @brief LED priority slots. A slot with a lower number has a higher priority.
 */
typedef enum {
    LED_PRIO_FAULT,
    LED_PRIO_STORAGE,
    LED_PRIO_BLE,
    LED_PRIO_MEASURE,
    LED_PRIO_RESULT,
    LED_PRIO_BATTERY,
    LED_PRIO_POWER,
    LED_PRIO_COUNT,
} led_prio_e;

/**
 * @brief Set the LED request for one priority.
 *
 * The new request replaces any request that is already in the slot for @p prio. The pattern
 * starts at the time of this call. The function ignores the request when @p prio or @p pattern is
 * not valid. The slot and the LED keep their state.
 *
 * @param[in] prio         Priority slot. A slot with a lower number has a higher priority.
 * @param[in] color        Color to show during the "on" phase of the pattern.
 * @param[in] pattern      Blink pattern.
 * @param[in] period_ms    Time between flashes in ms. Only LED_PAT_BEAT uses this value.
 * @param[in] duration_ms  Time in ms after which the request ends. Use 0 to keep the request
 *                         until led_clear() is called.
 */
void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms);

/**
 * @brief Remove the LED request for one priority.
 *
 * The LED shows the next active slot of lower priority, or turns off if there is none. The
 * function ignores a @p prio that is not valid.
 *
 * @param[in] prio  Priority slot to clear.
 */
void led_clear(led_prio_e prio);

/**
 * @brief Remove all LED requests.
 *
 * The function clears the slot of every priority. The LED turns off.
 */
void led_clear_all(void);

/**
 * @brief Get the color that the LED shows now.
 *
 * @return The color that the last update wrote to the LED pins.
 */
led_color_e led_current(void);

#endif  // LED_H
