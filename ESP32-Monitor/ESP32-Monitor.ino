// ============================================================
// ESP32 多维度 3D 打印智能监测终端 v1.0
// 主入口 ESP32-Monitor.ino
// Arduino IDE 开发
// ============================================================

#include "config.h"
#include "sensor_manager.h"
#include "alarm_manager.h"
#include "display_ui.h"
#include "web_dashboard.h"
#include "esp_task_wdt.h"

// ============================================================
// 分时调度时间戳
// ============================================================
static unsigned long lastSensorRead  = 0;
static unsigned long lastAlarmCheck  = 0;
static unsigned long lastWebPush     = 0;
static unsigned long lastStatusPrint = 0;
static uint32_t      loopCount      = 0;

// ============================================================
// setup() - 系统初始化
// ============================================================
void setup() {
  // 串口初始化
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println(F("======================================"));
  Serial.println(F("  3D 打印智能监测终端 v1.0"));
  Serial.println(F("  MCU: ESP32 WROOM-32"));
  Serial.println(F("======================================"));

  // 1. 初始化传感器子系统
  Serial.println(F("[Main] 1/6 初始化传感器..."));
  initSensors();

  // 传感器健康检查（一次性诊断所有外设）
  runSensorHealthCheck();

  // 2. 初始化报警子系统
  Serial.println(F("[Main] 2/6 初始化报警子系统..."));
  initAlarm();

  // 3. 初始化 OLED 显示 + 摇杆
  Serial.println(F("[Main] 3/6 初始化 OLED 显示..."));
  initDisplay();

  // 4. 启动 WiFi + Web 服务器 + mDNS (调试期间可注释跳过)
  // Serial.println(F("[Main] 4/6 启动 Web 服务..."));
  // initWebServer();

  // 5. 注册看门狗 (Core 3.x 已自动初始化 TWDT, 只需 add)
  esp_task_wdt_add(NULL);

  Serial.println(F("--------------------------------------"));
  Serial.println(F("[Main] 系统初始化完成, 进入主循环"));
  Serial.println(F("--------------------------------------"));

  // 立即采集一次 + 渲染首页 (不等 500ms 定时器, WiFi 期间也有画面)
  {
    SensorData initData = readAllSensors();
    updateAlarm(initData);
    updateUI(initData, getAlarmState());
  }
}

// ============================================================
// loop() - 主循环（分时调度）
// ============================================================
void loop() {
  unsigned long now = millis();

  // --- 喂狗 ---
  esp_task_wdt_reset();

  // --- 传感器采集 (每 SENSOR_SAMPLE_INTERVAL_MS) ---
  if (now - lastSensorRead >= SENSOR_SAMPLE_INTERVAL_MS) {
    lastSensorRead = now;

    SensorData data = readAllSensors();

    // 即时报警判断
    updateAlarm(data);

    // 更新 OLED 显示
    updateUI(data, getAlarmState());

    // 调试输出 (每 2 秒一次，避免刷屏)
    if (now - lastStatusPrint >= 2000) {
      lastStatusPrint = now;
      loopCount++;
      Serial.printf("[Loop #%u] ", loopCount);
      if (data.dhtValid)     Serial.printf("DHT:%.1fC/%.1f%% ", data.dhtTemp, data.dhtHumidity);
      else                   Serial.printf("DHT:FAIL ");
      if (data.dsValid)      Serial.printf("Body:%.1fC ", data.bodyTemp);
      else                   Serial.printf("Body:-- ");
      if (data.ultraValid)   Serial.printf("Dist:%.1fcm ", data.distanceCm);
      else                   Serial.printf("Dist:-- ");
      Serial.printf("MQ135:%u Light:%u Door:%s\n",
                    data.mq135Raw, data.lightRaw,
                    data.doorOpen ? "OPEN" : "CLOSED");
    }
  }

  // --- Web SSE 推送 (每 WEB_PUSH_INTERVAL_MS) ---
  if (now - lastWebPush >= WEB_PUSH_INTERVAL_MS) {
    lastWebPush = now;

    // 推送当前快照（不重新采集，用最新缓存）
    SensorData latest = getLatestSensorData();
    AlarmState alarm  = getAlarmState();
    pushSensorSSE(latest, alarm);
  }

  // 让出 CPU 给后台任务（WiFi、Web 服务器异步处理）
  delay(1);
}
