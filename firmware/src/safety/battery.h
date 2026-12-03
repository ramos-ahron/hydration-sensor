#ifndef BATTERY_H
#define BATTERY_H

#include "safety/safety.h"

battery_level_e batt_classify(battery_level_e prev, int mv);

#endif
