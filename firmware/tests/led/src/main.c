#include "ui/led.h"

#include <zephyr/ztest.h>

static void before(void *f)
{
    ARG_UNUSED(f);
    led_clear_all();
}
ZTEST_SUITE(led, NULL, NULL, before, NULL, NULL);

static void assert_led_after(int32_t ms, led_color_e want, const char *what)
{
    k_msleep(ms);
    zassert_equal(led_current(), want, "%s: LED %d, want %d", what, led_current(), want);
}

ZTEST(led, test_slow)
{
    led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW, 0, 0);
    assert_led_after(250, LED_BLUE, "slow at 250 ms");
    assert_led_after(500, LED_OFF, "slow at 750 ms");
    assert_led_after(500, LED_BLUE, "slow at 1250 ms");
}

ZTEST(led, test_fast)
{
    led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_FAST, 0, 0);
    assert_led_after(60, LED_BLUE, "fast at 60 ms");
    assert_led_after(130, LED_OFF, "fast at 190 ms");
}

ZTEST(led, test_triple)
{
    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_STEADY, 0, 0);
    led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE, 0, 0);
    assert_led_after(50, LED_BLUE, "triple at 50 ms, flash 1");
    assert_led_after(100, LED_OFF, "triple at 150 ms");
    assert_led_after(100, LED_BLUE, "triple at 250 ms, flash 2");
    assert_led_after(100, LED_OFF, "triple at 350 ms");
    assert_led_after(100, LED_BLUE, "triple at 450 ms, flash 3");
    assert_led_after(150, LED_WHITE, "triple done at 600 ms, POWER below it");
    led_clear(LED_PRIO_POWER);
    assert_led_after(20, LED_OFF, "POWER cleared");
}

ZTEST(led, test_beat)
{
    led_request(LED_PRIO_BATTERY, LED_YELLOW, LED_PAT_BEAT, 1000, 0);
    assert_led_after(50, LED_YELLOW, "1000 ms beat at 50 ms");
    assert_led_after(450, LED_OFF, "1000 ms beat at 500 ms");
    assert_led_after(550, LED_YELLOW, "1000 ms beat at 1050 ms");
}

ZTEST(led, test_duration)
{
    led_request(LED_PRIO_FAULT, LED_RED, LED_PAT_STEADY, 0, 300);
    assert_led_after(150, LED_RED, "300 ms steady at 150 ms");
    assert_led_after(300, LED_OFF, "300 ms steady at 450 ms");
}

ZTEST(led, test_priority_order)
{
    static const led_color_e col[LED_PRIO_COUNT] = { LED_RED,   LED_YELLOW, LED_BLUE, LED_MAGENTA,
                                                     LED_GREEN, LED_CYAN,   LED_WHITE };

    for (int p = LED_PRIO_COUNT - 1; p >= 0; p--) {
        led_request(p, col[p], LED_PAT_STEADY, 0, 0);
    }
    for (int p = 0; p < LED_PRIO_COUNT; p++) {
        k_msleep(20);
        zassert_equal(led_current(), col[p], "prios %d and below set: LED %d, want %d", p,
                      led_current(), col[p]);
        led_clear(p);
    }
    assert_led_after(20, LED_OFF, "every prio cleared");
}

ZTEST(led, test_resume_and_battery_hidden)
{
    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_STEADY, 0, 0);
    led_request(LED_PRIO_BATTERY, LED_YELLOW, LED_PAT_BEAT, 1000, 0);
    led_request(LED_PRIO_RESULT, LED_GREEN, LED_PAT_STEADY, 0, 0);
    assert_led_after(50, LED_GREEN, "RESULT over BATTERY at 50 ms");
    assert_led_after(500, LED_GREEN, "RESULT over BATTERY at 550 ms");
    led_clear(LED_PRIO_RESULT);
    assert_led_after(20, LED_OFF, "BATTERY beat off phase at 570 ms");
    assert_led_after(500, LED_YELLOW, "BATTERY beat on phase at 1070 ms");
}

ZTEST(led, test_replace_and_clear_all)
{
    led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_STEADY, 0, 0);
    assert_led_after(20, LED_BLUE, "blue at BLE");
    led_request(LED_PRIO_BLE, LED_CYAN, LED_PAT_STEADY, 0, 0);
    assert_led_after(20, LED_CYAN, "cyan replaced blue at BLE");
    led_request(LED_PRIO_POWER, LED_WHITE, LED_PAT_STEADY, 0, 0);
    led_clear_all();
    assert_led_after(20, LED_OFF, "clear all");
}

ZTEST(led, test_out_of_range_request_is_ignored)
{
    led_request(LED_PRIO_RESULT, LED_GREEN, LED_PAT_STEADY, 0, 0);
    assert_led_after(50, LED_GREEN, "green steady at RESULT");
    led_request(LED_PRIO_RESULT, LED_RED, (led_pattern_e)99, 0, 0);
    assert_led_after(50, LED_GREEN, "red with pattern 99 replaced green");
    led_request(LED_PRIO_RESULT, LED_RED, LED_PAT_COUNT, 0, 0);
    assert_led_after(50, LED_GREEN, "red with LED_PAT_COUNT replaced green");
    led_request(LED_PRIO_COUNT, LED_RED, LED_PAT_STEADY, 0, 0);
    assert_led_after(50, LED_GREEN, "red at LED_PRIO_COUNT showed");
    led_clear(LED_PRIO_COUNT);
    assert_led_after(20, LED_GREEN, "clear of LED_PRIO_COUNT changed the LED");
}
