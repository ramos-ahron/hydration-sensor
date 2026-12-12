#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include "fsm/fsm_post.h"
#include "fsm/state_common.h"

#include <zephyr/kernel.h>

extern struct k_msgq fsm_msgq;

typedef enum {
    FSM_TIMER_BOOT,
    FSM_TIMER_SLEEP_GUARD,
    FSM_TIMER_MEASURE,
    FSM_TIMER_PAIRING,
    FSM_TIMER_COUNT,
} fsm_timer_e;

void state_machine_init(void);

void state_machine_process_event(state_event_e event);

state_top_e state_machine_state(void);

void fsm_timer_start(fsm_timer_e timer, state_event_e event, uint32_t ms);

void fsm_timer_stop(fsm_timer_e timer);

void fsm_stop_activity(void);

#endif
