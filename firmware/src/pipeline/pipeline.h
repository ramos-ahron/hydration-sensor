#ifndef PIPELINE_H
#define PIPELINE_H

#include <stdint.h>

typedef enum {
    PIPELINE_REJECT_NONE,
    PIPELINE_REJECT_CHARGING,
    PIPELINE_REJECT_AFE,
    PIPELINE_REJECT_MATH,
    PIPELINE_REJECT_MOTION,
} pipeline_reject_e;

struct pipeline_result {
    pipeline_reject_e reject;
    int16_t temp_centi_c;
    int16_t a_rms_mm_s2;
    int16_t battery_mv;
};

void pipeline_measure(void);

void pipeline_process(void);

const struct pipeline_result *pipeline_result(void);

void pipeline_stop(void);

#endif
