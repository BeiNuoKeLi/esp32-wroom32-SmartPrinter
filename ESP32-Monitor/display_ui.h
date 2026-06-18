#ifndef DISPLAY_UI_H
#define DISPLAY_UI_H

#include <Arduino.h>
#include "sensor_manager.h"
#include "alarm_manager.h"

// ============================================================
// 菜单页面枚举
// ============================================================
enum MenuPage {
  PAGE_MAIN = 0,        // 主页面：传感器摘要总览
  PAGE_DETAIL_DHT,      // DHT11 温湿度详情
  PAGE_DETAIL_DS18B20,  // DS18B20 机身温度详情
  PAGE_DETAIL_ULTRASONIC, // 超声波测距详情
  PAGE_DETAIL_MQ135,    // MQ135 空气质量详情
  PAGE_DETAIL_LIGHT,    // 光敏仓门详情
  PAGE_ALARM_STATUS,    // 告警状态页
  PAGE_COUNT            // 页面总数（用于循环）
};

// ============================================================
// 摇杆方向枚举
// ============================================================
enum JoystickDir {
  JOY_NONE   = 0,
  JOY_UP     = 1,
  JOY_DOWN   = 2,
  JOY_LEFT   = 3,
  JOY_RIGHT  = 4,
  JOY_PRESS  = 5
};

// ============================================================
// 初始化显示子系统（OLED + 摇杆输入）
// ============================================================
void initDisplay();

// ============================================================
// 更新 UI：读取摇杆、更新菜单状态、渲染当前页面
// 应在主循环中按刷新间隔调用
// ============================================================
void updateUI(const SensorData& data, const AlarmState& alarm);

// ============================================================
// 获取当前页面
// ============================================================
MenuPage getCurrentPage();

#endif // DISPLAY_UI_H
