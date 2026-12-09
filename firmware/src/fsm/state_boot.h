#ifndef STATE_BOOT_H
#define STATE_BOOT_H

#include "crash/crash_report.h"
#include "fsm/state_common.h"

void state_boot_run(state_top_e from);

void state_boot_failure(crash_init_step_e *step, int *err);

#endif
