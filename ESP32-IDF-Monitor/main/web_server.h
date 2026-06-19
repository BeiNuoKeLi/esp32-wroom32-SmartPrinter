#pragma once
#include "sensors.h"
#include "alarm.h"

// 启动 WiFi + mDNS + HTTP Server (阻塞式, 确保就绪后返回)
void web_server_start(void);

// 主循环调用, 将最新传感器数据、报警级别和报警原因发布到 HTTP handler 可见的全局副本
void web_server_publish_sensors(const sensor_data_t* d, alarm_level_t al, const char* alarm_reason);

// 返回当前 IP 地址字符串 (如 "10.16.234.99"), WiFi 未连接时返回 NULL
const char* web_server_get_ip(void);
