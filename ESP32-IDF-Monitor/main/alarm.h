#pragma once
#include "sensors.h"

typedef enum { ALARM_OFF, ALARM_WARN, ALARM_CRIT } alarm_level_t;

void alarm_init(void);
alarm_level_t alarm_check(const sensor_data_t* d);
