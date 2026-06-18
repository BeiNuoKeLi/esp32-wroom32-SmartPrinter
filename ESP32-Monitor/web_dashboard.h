#ifndef WEB_DASHBOARD_H
#define WEB_DASHBOARD_H

#include <Arduino.h>
#include "sensor_manager.h"
#include "alarm_manager.h"

// ============================================================
// 初始化 Web 子系统
// 连接 WiFi（STA 优先，失败则 AP 降级）
// 启动 mDNS 广播 + 异步 HTTP 服务器 + SSE
// ============================================================
void initWebServer();

// ============================================================
// 推送传感器数据到所有 SSE 客户端
// 在主循环中按 WEB_PUSH_INTERVAL_MS 调用
// ============================================================
void pushSensorSSE(const SensorData& data, const AlarmState& alarm);

// ============================================================
// 处理异步 Web 事件（ESPAsyncWebServer 内部事件循环）
// 应在主循环每次调用
// ============================================================
void handleWebEvents();

// ============================================================
// 获取当前 IP 地址字符串
// ============================================================
String getDeviceIP();

#endif // WEB_DASHBOARD_H
