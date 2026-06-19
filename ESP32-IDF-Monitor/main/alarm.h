#pragma once
#include "sensors.h"

typedef enum { ALARM_OFF, ALARM_WARN, ALARM_CRIT } alarm_level_t;

// 运行时报警阈值结构体 (可通过 Web 面板修改, 持久化到 NVS)
typedef struct {
    float   dist_cm;      // 距离报警阈值 (cm)
    uint16_t mq135_raw;   // MQ135 空气质量报警阈值 (ADC 原始值)
    float   humi_pct;     // 湿度报警阈值 (%)
    float   temp_c;       // 温度报警阈值 (°C)
    float   body_c;       // 体温报警阈值 (°C)
    uint16_t light_raw;   // 光敏/门磁报警阈值 (ADC低于此值=亮=门开)
} alarm_thresholds_t;

void alarm_init(void);
alarm_level_t alarm_check(const sensor_data_t* d);

// 返回报警级别, 并将具体原因写入 reason 缓冲区 (如 "距离过近,空气超标")
alarm_level_t alarm_check_detail(const sensor_data_t* d, char* reason, int reason_len);

// 阈值运行时管理 API
void alarm_thresholds_load(void);                            // 从 NVS 加载, 失败则使用 config.h 默认值
void alarm_thresholds_save(const alarm_thresholds_t* t);     // 写入 NVS
const alarm_thresholds_t* alarm_thresholds_get(void);        // 获取当前阈值(只读指针)
