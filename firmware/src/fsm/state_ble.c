#include "ble/ble_service.h"
#include "common/enum_to_string.h"
#include "fsm/state_ble.h"
#include "fsm/state_machine.h"
#include "fsm/uplink.h"
#include "ui/led.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>

struct ble_transition {
    ble_state_e from;
    state_event_e event;
    ble_state_e to;
};

LOG_MODULE_DECLARE(fsm, LOG_LEVEL_INF);

static const struct ble_transition ble_transitions[] = {
    { BLE_STATE_BLE_IDLE, STATE_EVENT_BUTTON_LONG, BLE_STATE_PAIRING },
    { BLE_STATE_BLE_IDLE, STATE_EVENT_CONNECTION_COMPLETE, BLE_STATE_CONNECTED },
    { BLE_STATE_PAIRING, STATE_EVENT_BUTTON_SHORT, BLE_STATE_BLE_IDLE },
    { BLE_STATE_PAIRING, STATE_EVENT_CONNECTION_COMPLETE, BLE_STATE_CONNECTED },
    { BLE_STATE_PAIRING, STATE_EVENT_PAIRING_TIMEOUT, BLE_STATE_BLE_IDLE },
    { BLE_STATE_CONNECTED, STATE_EVENT_BUTTON_LONG, BLE_STATE_BLE_IDLE },
    { BLE_STATE_CONNECTED, STATE_EVENT_LINK_LOST, BLE_STATE_DISCONNECTED },
    { BLE_STATE_DISCONNECTED, STATE_EVENT_BLE_IDLE, BLE_STATE_BLE_IDLE },
};

static ble_state_e ble_state;

/**
 * @brief Enter a BLE substate.
 *
 * The function asserts that the transition is legal. Then it stores @p to as the current BLE
 * state.
 *
 * @param[in] from  State that the BLE region leaves. Only the assertions use this value.
 * @param[in] to    State that the BLE region enters.
 */
static void ble_enter(ble_state_e from, ble_state_e to)
{
    ARG_UNUSED(from);

    fsm_timer_stop(FSM_TIMER_PAIRING);
    led_clear(LED_PRIO_BLE);
    uplink_reset();

    switch (to) {
        case BLE_STATE_BLE_IDLE:
            __ASSERT(from == BLE_STATE_BLE_IDLE
                         || from == BLE_STATE_PAIRING
                         || from == BLE_STATE_CONNECTED
                         || from == BLE_STATE_DISCONNECTED,
                     "BLE_IDLE entered from %d", from);
            ble_disconnect();
            ble_adv_bonded();
            break;
        case BLE_STATE_PAIRING:
            __ASSERT(from == BLE_STATE_BLE_IDLE, "PAIRING entered from %d", from);
            ble_adv_pairing();
            led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_SLOW, 0, 0);
            fsm_timer_start(FSM_TIMER_PAIRING, STATE_EVENT_PAIRING_TIMEOUT,
                            CONFIG_PAIRING_TIMEOUT_S * MSEC_PER_SEC);
            break;
        case BLE_STATE_CONNECTED:
            __ASSERT(from == BLE_STATE_PAIRING || from == BLE_STATE_BLE_IDLE,
                     "CONNECTED entered from %d", from);
            led_request(LED_PRIO_BLE, LED_BLUE, LED_PAT_TRIPLE, 0, 0);
            uplink_connected();
            fsm_post(STATE_EVENT_TX_KICK);
            break;
        case BLE_STATE_DISCONNECTED:
            __ASSERT(from == BLE_STATE_CONNECTED, "DISCONNECTED entered from %d", from);
            fsm_post(STATE_EVENT_BLE_IDLE);
            break;
    }
    ble_state = to;
}

void state_ble_run(void)
{
    uplink_wake();
    ble_enter(BLE_STATE_BLE_IDLE, BLE_STATE_BLE_IDLE);
    LOG_INF("BLE start -> %s", ble_state_to_string(ble_state));
}

bool state_ble_process_event(state_event_e event, bool measurement_busy)
{
    if (event == STATE_EVENT_BUTTON_LONG && measurement_busy) {
        return false;
    }

    if (ble_state == BLE_STATE_CONNECTED && uplink_process_event(event)) {
        return true;
    }

    for (size_t i = 0; i < ARRAY_SIZE(ble_transitions); i++) {
        const struct ble_transition *t = &ble_transitions[i];
        if (t->from == ble_state && t->event == event) {
            LOG_INF("%s -> %s (%s)", ble_state_to_string(t->from), ble_state_to_string(t->to),
                    state_event_to_string(event));
            ble_enter(t->from, t->to);
            return true;
        }
    }
    return false;
}

bool state_ble_pairing(void)
{
    return ble_state == BLE_STATE_PAIRING;
}

bool state_ble_sleep_period_end(void)
{
    const bool holds = uplink_sleep_period_end();

    return ble_state == BLE_STATE_CONNECTED && holds;
}

/**
 * @brief Count the Unsendable records that the Uplink skipped since boot. This is a test hook.
 *
 * tests/uplink declares this function. It forwards to uplink_skip_count(), which owns the count.
 * Call the function from the thread that runs the state machine.
 *
 * @return Number of skips since boot.
 */
uint32_t state_ble_skip_count(void)
{
    return uplink_skip_count();
}
