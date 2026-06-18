#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "config.h"

typedef struct {
    float dht_temp, dht_humi;  bool dht_ok;
    float ds_temp;             bool ds_ok;
    float dist_cm;             bool ultra_ok;
    uint16_t mq135_raw;
    uint16_t light_raw;
    uint16_t joy_x, joy_y;     bool joy_sw;
} sensor_data_t;

void sensors_init(void);
bool sensors_read(sensor_data_t* d);
