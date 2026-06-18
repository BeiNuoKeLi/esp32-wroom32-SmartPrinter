#ifndef SENSOR_MANAGER_H
#define SENSOR_MANAGER_H

#include <Arduino.h>

// ============================================================
// 传感器统一数据结构体
// ============================================================
struct SensorData {
  // DHT11 温湿度
  float dhtTemp;       // 温度 ℃
  float dhtHumidity;   // 湿度 %RH
  bool  dhtValid;      // 读数有效

  // DS18B20 机身温度
  float bodyTemp;      // 温度 ℃
  bool  dsValid;       // 读数有效

  // HC-SR04 超声波测距
  float distanceCm;    // 距离 cm
  bool  ultraValid;    // 读数有效

  // MQ135 空气质量
  uint16_t mq135Raw;   // ADC 原始值 0~4095
  float    mq135Voltage; // 换算电压

  // 光敏电阻
  uint16_t lightRaw;   // ADC 原始值 0~4095
  bool     doorOpen;   // 仓门状态 (true=开门)

  // 摇杆
  uint16_t joyX;       // X 轴 ADC
  uint16_t joyY;       // Y 轴 ADC
  bool     joyPressed; // SW 按键
};

// ============================================================
// 初始化所有传感器
// ============================================================
void initSensors();

// ============================================================
// 读取全部传感器数据（含滑动滤波）
// 返回填充完整的 SensorData 结构体
// ============================================================
SensorData readAllSensors();

// ============================================================
// 获取最近一次传感器快照（不触发新采集）
// ============================================================
SensorData getLatestSensorData();

// ============================================================
// 传感器健康检查：一次性输出所有传感器连接状态
// 在 setup() 末尾调用，方便排查接线问题
// ============================================================
void runSensorHealthCheck();

#endif // SENSOR_MANAGER_H
