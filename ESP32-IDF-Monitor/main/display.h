#pragma once
#include "sensors.h"
#include <stdbool.h>

void display_init(void);
void display_update(const sensor_data_t* d);
