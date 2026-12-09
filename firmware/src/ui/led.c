#include "ui/led.h"

#include <errno.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>

#define LED_HAVE_PINS                                                                              \
    (DT_NODE_EXISTS(DT_ALIAS(red_led))                                                             \
     && DT_NODE_EXISTS(DT_ALIAS(green_led))                                                        \
     && DT_NODE_EXISTS(DT_ALIAS(blue_led)))
#define LED_FLASH_MS       100
#define LED_SLOW_HALF_MS   500
#define LED_FAST_HALF_MS   125
#define LED_TRIPLE_FLASHES 3
#define LED_TRIPLE_MS      ((2 * LED_TRIPLE_FLASHES - 1) * LED_FLASH_MS)
#define LED_NEVER          INT64_MAX

struct led_slot {
    bool active;
    led_color_e color;
    led_pattern_e pattern;
    uint32_t period_ms;
    int64_t start_ms;
    int64_t end_ms;
};

#if LED_HAVE_PINS
static const struct gpio_dt_spec leds[] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(red_led), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(green_led), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(blue_led), gpios),
};
#endif

static struct led_slot slots[LED_PRIO_COUNT];
static led_color_e cur_color;
static struct k_spinlock lock;
static void led_work_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(led_work, led_work_fn);

static bool led_phase(const struct led_slot *s, int64_t now, int64_t *next, bool *done)
{
    int64_t t = now - s->start_ms;
    int64_t half = 0;
    *done = false;

    switch (s->pattern) {
        case LED_PAT_SLOW:
            half = LED_SLOW_HALF_MS;
            break;

        case LED_PAT_FAST:
            half = LED_FAST_HALF_MS;
            break;

        case LED_PAT_TRIPLE:
            if (t >= (int64_t)LED_TRIPLE_MS) {
                *done = true;
                return false;
            }
            half = LED_FLASH_MS;
            break;

        case LED_PAT_BEAT: {
            int64_t p = MAX((int64_t)s->period_ms, (int64_t)LED_FLASH_MS);
            int64_t base = s->start_ms + (t / p) * p;
            bool on = (t % p) < LED_FLASH_MS;

            *next = on ? base + LED_FLASH_MS : base + p;
            return on;
        }

        case LED_PAT_STEADY:
        case LED_PAT_COUNT:
            *next = LED_NEVER;
            return true;
    }
    *next = s->start_ms + (t / half + 1) * half;
    return ((t / half) & 1) == 0;
}

static led_color_e led_resolve(int64_t now_ms, int64_t *next_change_ms)
{
    led_color_e color = LED_OFF;
    bool found = false;
    *next_change_ms = LED_NEVER;

    for (int i = 0; i < LED_PRIO_COUNT; i++) {
        struct led_slot *s = &slots[i];
        int64_t next;
        bool done;
        bool on;

        if (!s->active) {
            continue;
        }
        on = led_phase(s, now_ms, &next, &done);

        if (done || now_ms >= s->end_ms) {
            s->active = false;
            continue;
        }

        if (!found) {
            found = true;
            color = on ? s->color : LED_OFF;
            *next_change_ms = MIN(next, s->end_ms);
        }
    }
    return color;
}

static void led_update(void)
{
    k_spinlock_key_t key = k_spin_lock(&lock);
    int64_t now = k_uptime_get();
    int64_t next;

    cur_color = led_resolve(now, &next);
#if LED_HAVE_PINS
    for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
        (void)gpio_pin_set_dt(&leds[i], ((cur_color >> i) & 1U) != 0);
    }
#endif
    if (next == LED_NEVER) {
        k_work_cancel_delayable(&led_work);

    } else {
        k_work_reschedule(&led_work, K_MSEC(MAX(next - now, 1)));
    }
    k_spin_unlock(&lock, key);
}

static void led_work_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    led_update();
}

#if LED_HAVE_PINS
static int led_init(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
        if (!gpio_is_ready_dt(&leds[i])) {
            return -ENODEV;
        }
        int err = gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
        if (err) {
            return err;
        }
    }
    return 0;
}
SYS_INIT(led_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
#endif

void led_request(led_prio_e prio, led_color_e color, led_pattern_e pattern, uint32_t period_ms,
                 uint32_t duration_ms)
{
    if ((unsigned int)prio >= LED_PRIO_COUNT || (unsigned int)pattern >= LED_PAT_COUNT) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    int64_t now = k_uptime_get();

    slots[prio] = (struct led_slot){
        .active = true,
        .color = color,
        .pattern = pattern,
        .period_ms = period_ms,
        .start_ms = now,
        .end_ms = duration_ms ? now + duration_ms : LED_NEVER,
    };
    k_spin_unlock(&lock, key);
    led_update();
}

void led_clear(led_prio_e prio)
{
    if ((unsigned int)prio >= LED_PRIO_COUNT) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    slots[prio].active = false;
    k_spin_unlock(&lock, key);
    led_update();
}

void led_clear_all(void)
{
    k_spinlock_key_t key = k_spin_lock(&lock);
    for (int i = 0; i < LED_PRIO_COUNT; i++) {
        slots[i].active = false;
    }
    k_spin_unlock(&lock, key);
    led_update();
}

led_color_e led_current(void)
{
    return cur_color;
}
