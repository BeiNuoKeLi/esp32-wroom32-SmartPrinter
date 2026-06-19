#pragma once
#include "sensors.h"
#include <stdint.h>
#include <stdbool.h>

// 菜单页面
typedef enum {
    PAGE_MAIN,
    PAGE_DETAIL_DHT,
    PAGE_DETAIL_DS18B20,
    PAGE_DETAIL_ULTRASONIC,
    PAGE_DETAIL_MQ135,
    PAGE_DETAIL_LIGHT,
    PAGE_COUNT
} menu_page_t;

// 摇杆方向
typedef enum {
    JOY_NONE,
    JOY_UP, JOY_DOWN, JOY_LEFT, JOY_RIGHT,
    JOY_PRESS
} joy_dir_t;

void display_init(void);
void display_update(const sensor_data_t* d);
menu_page_t display_get_page(void);
void display_show_ip(const char* ip);   // 在 OLED 上显示 IP 地址 3 秒
