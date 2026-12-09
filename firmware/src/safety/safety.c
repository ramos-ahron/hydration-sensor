#include "fsm/fsm_post.h"
#include "hs/thresholds.h"
#include "safety/battery.h"
#include "safety/safety.h"

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/task_wdt/task_wdt.h>

#if defined(CONFIG_HAS_NRFX)
#include <hal/nrf_power.h>
#endif

#define BATT_UNKNOWN (-1)

LOG_MODULE_REGISTER(safety, LOG_LEVEL_INF);

#if DT_NODE_HAS_PROP(DT_PATH(zephyr_user), io_channels)
#define HAS_BATT_ADC 1
static const struct adc_dt_spec batt_adc = ADC_DT_SPEC_GET(DT_PATH(zephyr_user));
static bool batt_adc_ok;
#endif

static bool inited;
static bool reset_read;
static uint32_t reset_cause;
static bool wdt_ok;
static int wdt_id = -1;

static int batt_mv_last = BATT_UNKNOWN;
static int batt_override = BATT_UNKNOWN;
static atomic_t vbus_override = ATOMIC_INIT(SAFETY_VBUS_OVERRIDE_OFF);
static battery_level_e batt_lvl = BATTERY_LEVEL_OK;
static K_MUTEX_DEFINE(batt_lock);

static void batt_work_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(batt_work, batt_work_fn);

static void reset_cause_read(void)
{
    uint32_t cause = 0;

    if (reset_read) {
        return;
    }
    reset_read = true;
    if (hwinfo_get_reset_cause(&cause) == 0) {
        reset_cause = cause;
        (void)hwinfo_clear_reset_cause();
    }
}

static int batt_read_hw(void)
{
#ifdef HAS_BATT_ADC
    int16_t raw;
    struct adc_sequence seq = { .buffer = &raw, .buffer_size = sizeof(raw) };
    int32_t mv;

    if (!batt_adc_ok || adc_sequence_init_dt(&batt_adc, &seq) || adc_read_dt(&batt_adc, &seq)) {
        return BATT_UNKNOWN;
    }
    mv = raw;
    if (adc_raw_to_millivolts_dt(&batt_adc, &mv)) {
        return BATT_UNKNOWN;
    }
    return mv < 0 ? 0 : mv;
#else
    return BATT_UNKNOWN;
#endif
}

static void batt_evaluate(bool periodic)
{
    k_mutex_lock(&batt_lock, K_FOREVER);
    const int mv = batt_override >= 0 ? batt_override : batt_read_hw();
    const battery_level_e lvl = batt_classify(batt_lvl, mv);
    const bool changed = lvl != batt_lvl;

    batt_mv_last = mv;
    batt_lvl = lvl;
    if (changed || (periodic && lvl == BATTERY_LEVEL_CRITICAL)) {
        fsm_post(STATE_EVENT_BATTERY_CHANGED);
    }
    k_mutex_unlock(&batt_lock);
    if (changed) {
        LOG_INF("battery %d mV, level %d", mv, lvl);
    }
}

static void batt_work_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    batt_evaluate(true);
    (void)k_work_schedule(&batt_work, K_MSEC(BATTERY_PERIOD_MS));
}

#ifdef CONFIG_BENCH_HOOKS
void safety_set_batt_override(uint16_t mv)
{
    batt_override = mv;
    batt_evaluate(false);
}

void safety_clear_batt_override(void)
{
    batt_override = BATT_UNKNOWN;
    batt_evaluate(false);
}

void safety_set_vbus_override(safety_vbus_override_e override)
{
    atomic_set(&vbus_override, override);
}
#endif

int safety_init(void)
{
    const struct device *hw_wdt = NULL;
    int err;

    if (inited) {
        return 0;
    }
    inited = true;
    reset_cause_read();

#if defined(CONFIG_TASK_WDT_HW_FALLBACK) && defined(CONFIG_WATCHDOG)
    hw_wdt = DEVICE_DT_GET_OR_NULL(DT_ALIAS(watchdog0));
    if (hw_wdt != NULL && !device_is_ready(hw_wdt)) {
        hw_wdt = NULL;
    }
#endif

    err = task_wdt_init(hw_wdt);
    wdt_ok = err == 0;
    if (!wdt_ok) {
        LOG_WRN("task watchdog init failed (err %d); the drive is refused", err);
    }

    (void)safety_drive_begin();
    safety_drive_end();

#ifdef HAS_BATT_ADC
    batt_adc_ok = adc_is_ready_dt(&batt_adc) && adc_channel_setup_dt(&batt_adc) == 0;
    if (!batt_adc_ok) {
        LOG_WRN("battery ADC unavailable");
    }
#else
    LOG_WRN("no battery ADC channel");
#endif

    batt_evaluate(false);
    (void)k_work_schedule(&batt_work, K_MSEC(BATTERY_PERIOD_MS));
    return 0;
}

bool safety_vbus_present(void)
{
    switch ((safety_vbus_override_e)atomic_get(&vbus_override)) {
        case SAFETY_VBUS_OVERRIDE_ABSENT:
            return false;
        case SAFETY_VBUS_OVERRIDE_PRESENT:
            return true;
        case SAFETY_VBUS_OVERRIDE_OFF:
            break;
    }
#if defined(NRF_POWER) && NRF_POWER_HAS_USBREG
    return nrf_power_usbregstatus_vbusdet_get(NRF_POWER);
#else
    return false;
#endif
}

int safety_check(void)
{
    if (!safety_vbus_present()) {
        return 0;
    }
    if (IS_ENABLED(CONFIG_BENCH_ALLOW_USB)) {
        LOG_INF("VBUS present, bench override lets the measurement through");
        return 0;
    }
    LOG_INF("VBUS present, measurement locked out");
    return -EPERM;
}

int safety_drive_begin(void)
{
    if (!wdt_ok) {
        return -ENODEV;
    }
    if (wdt_id >= 0) {
        (void)task_wdt_feed(wdt_id);
        return 0;
    }
    wdt_id = task_wdt_add(DRIVE_WDT_MS, NULL, NULL);
    if (wdt_id < 0) {
        LOG_WRN("drive watchdog add failed (err %d)", wdt_id);
        return wdt_id;
    }
    return 0;
}

void safety_drive_feed(void)
{
    if (wdt_id >= 0) {
        (void)task_wdt_feed(wdt_id);
    }
}

void safety_drive_end(void)
{
    if (wdt_id >= 0) {
        (void)task_wdt_delete(wdt_id);
        wdt_id = -1;
    }
}

uint32_t safety_reset_cause(void)
{
    reset_cause_read();
    return reset_cause;
}

int battery_mv(void)
{
    return batt_mv_last;
}

battery_level_e battery_level(void)
{
    return batt_lvl;
}

#ifdef CONFIG_SHELL
#include "common/enum_to_string.h"

#include <string.h>

#include <zephyr/shell/shell.h>

static int cmd_batt(const struct shell *sh, size_t argc, char **argv)
{
#ifdef CONFIG_BENCH_HOOKS
    int err = 0;

    if (argc > 1) {
        if (strcmp(argv[1], "auto") == 0) {
            safety_clear_batt_override();
        } else {
            const long mv = shell_strtol(argv[1], 10, &err);

            if (err || mv < 0 || mv > UINT16_MAX) {
                shell_error(sh, "usage: hs batt [<mv>|auto]");
                return -EINVAL;
            }
            safety_set_batt_override((uint16_t)mv);
        }
    }
#endif
    if (batt_override >= 0) {
        shell_print(sh, "batt mv=%d level=%s override=%d", battery_mv(),
                    battery_level_to_string(battery_level()), batt_override);
    } else {
        shell_print(sh, "batt mv=%d level=%s override=off", battery_mv(),
                    battery_level_to_string(battery_level()));
    }
    return 0;
}

static int cmd_vbus(const struct shell *sh, size_t argc, char **argv)
{
#ifdef CONFIG_BENCH_HOOKS
    if (argc > 1) {
        if (strcmp(argv[1], "auto") == 0) {
            safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_OFF);
        } else if (strcmp(argv[1], "0") == 0) {
            safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_ABSENT);
        } else if (strcmp(argv[1], "1") == 0) {
            safety_set_vbus_override(SAFETY_VBUS_OVERRIDE_PRESENT);
        } else {
            shell_error(sh, "usage: hs vbus [0|1|auto]");
            return -EINVAL;
        }
    }
#endif
    const int bench = IS_ENABLED(CONFIG_BENCH_ALLOW_USB);

    const safety_vbus_override_e override = (safety_vbus_override_e)atomic_get(&vbus_override);

    if (override != SAFETY_VBUS_OVERRIDE_OFF) {
        shell_print(sh, "vbus present=%d override=%d bench_allow=%d", safety_vbus_present(),
                    override == SAFETY_VBUS_OVERRIDE_PRESENT, bench);
    } else {
        shell_print(sh, "vbus present=%d override=off bench_allow=%d", safety_vbus_present(),
                    bench);
    }
    return 0;
}

#ifdef CONFIG_BENCH_HOOKS
SHELL_SUBCMD_ADD((hs), batt, NULL, "Battery: hs batt [<mv>|auto]", cmd_batt, 1, 1);
SHELL_SUBCMD_ADD((hs), vbus, NULL, "VBUS: hs vbus [0|1|auto]", cmd_vbus, 1, 1);
#else
SHELL_SUBCMD_ADD((hs), batt, NULL, "Battery: hs batt", cmd_batt, 1, 0);
SHELL_SUBCMD_ADD((hs), vbus, NULL, "VBUS: hs vbus", cmd_vbus, 1, 0);
#endif
#endif
