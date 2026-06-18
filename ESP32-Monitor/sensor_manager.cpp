#include "sensor_manager.h"
#include "config.h"

// 传感器库
#include <OneWire.h>
#include <DallasTemperature.h>

// ============================================================
// 自定义 DHT11 驱动 (脉冲宽度法, 对齐 SmartMonitor)
// 替换 DHT.h 库 — ESP32 Core 3.x 上时序不可靠
// ============================================================
#define DHT11_TIMEOUT_US  200

static bool dht11_wait_level(int level, int timeout_us) {
  int waited = 0;
  while (digitalRead(PIN_DHT11) != level) {
    if (++waited > timeout_us) return false;
    delayMicroseconds(1);
  }
  return true;
}

static bool dht11_read_raw(uint8_t* buf) {
  memset(buf, 0, 5);

  // 1. 发送起始信号: 主机拉低 >=18ms
  pinMode(PIN_DHT11, OUTPUT);
  digitalWrite(PIN_DHT11, LOW);
  delay(20);                     // 20ms 低电平
  digitalWrite(PIN_DHT11, HIGH);
  delayMicroseconds(30);         // 30µs 高电平
  pinMode(PIN_DHT11, INPUT);     // 释放总线

  // 2. 等待传感器响应 (低 80µs + 高 80µs)
  if (!dht11_wait_level(0, 100)) return false;   // 等传感器拉低
  if (!dht11_wait_level(1, 100)) return false;   // 等传感器拉高
  if (!dht11_wait_level(0, 100)) return false;   // 等数据起始低电平

  // 3. 读取 40 位数据 (脉冲宽度法, 对齐 SmartMonitor)
  for (int b = 0; b < 5; b++) {
    for (int i = 7; i >= 0; i--) {
      if (!dht11_wait_level(1, DHT11_TIMEOUT_US)) return false;  // 等 bit 起始高电平
      // 测量高电平宽度: >45us = bit 1, <=45us = bit 0
      int high_us = 0;
      while (digitalRead(PIN_DHT11) == 1) {
        delayMicroseconds(1);
        if (++high_us > 100) return false;
      }
      if (high_us > 45) buf[b] |= (1 << i);
    }
  }

  // 4. 校验和
  return (buf[0] + buf[1] + buf[2] + buf[3]) == buf[4];
}

// 返回: false=失败, true=成功 (temp/humi 只填充整数, DHT11 精度 1°C/1%)
static bool readDHT11(float* temp, float* humi) {
  uint8_t buf[5];
  portDISABLE_INTERRUPTS();  // ESP32 上必须关中断保护时序
  bool ok = dht11_read_raw(buf);
  portENABLE_INTERRUPTS();
  if (!ok) return false;
  *humi = buf[0];  // DHT11 小数恒为 0
  *temp = buf[2];
  return true;
}

// ============================================================
// 全局对象
// ============================================================
static OneWire oneWire(PIN_DS18B20);
static DallasTemperature ds18b20(&oneWire);

static SensorData latestData;       // 最新快照

// 滑动滤波缓冲区
static uint16_t mq135Window[FILTER_WINDOW_SIZE];
static uint16_t lightWindow[FILTER_WINDOW_SIZE];
static uint8_t  filterIndex = 0;
static bool     filterFilled = false;

static unsigned long lastUltraRead  = 0;
static float         lastDistance   = 0;
static bool          ultraValid     = false;

// ============================================================
// 内部函数声明
// ============================================================
static float  readUltrasonic();
static float  slidingAverage(uint16_t* window, uint16_t newVal);
static uint16_t readAdcFiltered(uint8_t pin, uint16_t* window);

// ============================================================
// 初始化所有传感器
// ============================================================
void initSensors() {
  // DHT11 (自定义驱动, 开漏模式对齐 SmartMonitor)
  pinMode(PIN_DHT11, INPUT_PULLUP);   // 先用内部上拉代替外部电阻
  digitalWrite(PIN_DHT11, HIGH);
  delay(1000);                        // 上电稳定 1 秒

  // DS18B20
  ds18b20.begin();

  // HC-SR04 引脚
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  digitalWrite(PIN_TRIG, LOW);

  // 摇杆 SW 按键 (内部上拉，按下为 LOW)
  pinMode(PIN_JOYSTICK_SW, INPUT_PULLUP);

  // 模拟引脚无需 pinMode（ESP32 ADC 默认输入）

  // 清空滤波窗口
  memset(mq135Window, 0, sizeof(mq135Window));
  memset(lightWindow, 0, sizeof(lightWindow));
  memset(&latestData, 0, sizeof(latestData));

  Serial.println(F("[SensorManager] 全部传感器已初始化"));
}

// ============================================================
// 传感器健康检查（一次性诊断）
// ============================================================
void runSensorHealthCheck() {
  Serial.println();
  Serial.println(F("========== 传感器健康检查 =========="));

  // --- DHT11 (脉冲宽度法, 3次重试) ---
  Serial.printf("[Health] DHT11 @ GPIO%d: ", PIN_DHT11);
  float h = NAN, t = NAN;
  for (int retry = 0; retry < 3; retry++) {
    delay(250);  // DHT11 需要至少 1 秒间隔
    if (readDHT11(&t, &h)) break;
    if (retry < 2) Serial.print(".");
  }
  if (!isnan(h) && !isnan(t)) {
    Serial.printf("OK -> %.1fC, %.1f%%\n", t, h);
  } else {
    Serial.printf("FAIL (重试3次) -> 检查VCC/GND/DATA(GPIO%d) + 4.7k上拉\n", PIN_DHT11);
  }

  // --- DS18B20 ---
  Serial.printf("[Health] DS18B20 @ GPIO%d: ", PIN_DS18B20);
  int devCount = ds18b20.getDeviceCount();
  Serial.printf("设备数=%d, ", devCount);
  if (devCount > 0) {
    ds18b20.requestTemperatures();
    float bodyT = ds18b20.getTempCByIndex(0);
    if (bodyT != DEVICE_DISCONNECTED_C) {
      Serial.printf("OK -> %.2fC\n", bodyT);
    } else {
      Serial.printf("FAIL -> DEVICE_DISCONNECTED\n");
    }
  } else {
    Serial.printf("FAIL -> 无设备! 检查接线/上拉电阻(4.7k)\n");
  }

  // --- HC-SR04 (带逐次诊断) ---
  Serial.printf("[Health] HC-SR04 @ Trig=%d Echo=%d:\n", PIN_TRIG, PIN_ECHO);
  const int samples = ULTRASONIC_SAMPLES;
  float distances[samples];
  for (int i = 0; i < samples; i++) {
    digitalWrite(PIN_TRIG, LOW); delayMicroseconds(2);
    digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);
    long dur = pulseIn(PIN_ECHO, HIGH, 50000UL);
    distances[i] = (dur == 0) ? -1 : dur * 0.034f / 2.0f;
    Serial.printf("[Health]   采样%d: pulseIn=%ld us -> %.1f cm\n", i+1, dur, distances[i]);
    delay(30);
  }
  // 排序取中位数
  for (int i = 0; i < samples-1; i++)
    for (int j = 0; j < samples-1-i; j++)
      if (distances[j] > distances[j+1]) { float t=distances[j]; distances[j]=distances[j+1]; distances[j+1]=t; }
  float dist = distances[samples/2];
  if (dist > 0 && dist < 400) {
    Serial.printf("[Health]   -> 中位数 OK: %.1f cm\n", dist);
  } else {
    Serial.printf("[Health]   -> FAIL: 全部采样无回波! 检查:\n");
    Serial.printf("[Health]      1. VCC接5V(不是3.3V!)\n");
    Serial.printf("[Health]      2. Trig->GPIO%d Echo->GPIO%d\n", PIN_TRIG, PIN_ECHO);
    Serial.printf("[Health]      3. 传感器前方30cm内放障碍物\n");
  }

  // --- MQ135 ---
  uint16_t mqRaw = analogRead(PIN_MQ135);
  Serial.printf("[Health] MQ135 @ GPIO%d: raw=%u, 电压=%.3fV\n",
                PIN_MQ135, mqRaw, mqRaw * (3.3f / 4095.0f));

  // --- 光敏 ---
  uint16_t lightRaw = analogRead(PIN_PHOTORES);
  Serial.printf("[Health] 光敏 @ GPIO%d: raw=%u, %s\n",
                PIN_PHOTORES, lightRaw,
                lightRaw > ALARM_LIGHT_RAW ? "亮(门开?)" : "暗(门关)");

  // --- 摇杆 ---
  uint16_t jx = analogRead(PIN_JOYSTICK_X);
  uint16_t jy = analogRead(PIN_JOYSTICK_Y);
  bool sw = (digitalRead(PIN_JOYSTICK_SW) == LOW);
  Serial.printf("[Health] 摇杆 @ X=%d Y=%d SW=%d: X=%d Y=%d SW=%s\n",
                PIN_JOYSTICK_X, PIN_JOYSTICK_Y, PIN_JOYSTICK_SW,
                jx, jy, sw ? "按下" : "松开");
  int dx = (int)jx - JOYSTICK_CENTER;
  int dy = (int)jy - JOYSTICK_CENTER;
  Serial.printf("[Health]   摇杆偏移: dX=%d dY=%d (死区=%d)\n",
                dx, dy, JOYSTICK_DEADZONE);

  Serial.println(F("======================================"));
  Serial.println();
}

// ============================================================
// 读取全部传感器数据
// ============================================================
SensorData readAllSensors() {
  SensorData data;
  memset(&data, 0, sizeof(data));

  // --- DHT11 (脉冲宽度法, 带重试) ---
  float h = NAN, t = NAN;
  for (int retry = 0; retry < 2; retry++) {
    delay(250);
    if (readDHT11(&t, &h)) break;
  }
  if (!isnan(h) && !isnan(t)) {
    data.dhtHumidity = h;
    data.dhtTemp     = t;
    data.dhtValid    = true;
  } else {
    data.dhtValid = false;
  }

  // --- DS18B20 ---
  ds18b20.requestTemperatures();
  float bodyT = ds18b20.getTempCByIndex(0);
  if (bodyT != DEVICE_DISCONNECTED_C && bodyT > -55.0f) {
    data.bodyTemp = bodyT;
    data.dsValid  = true;
  } else {
    data.dsValid = false;
  }

  // --- HC-SR04 超声波 (受间隔限制) ---
  unsigned long now = millis();
  if (now - lastUltraRead >= ULTRASONIC_INTERVAL_MS) {
    lastDistance = readUltrasonic();
    lastUltraRead = now;
  }
  data.distanceCm = lastDistance;
  data.ultraValid = (lastDistance > 0 && lastDistance < 400);

  // --- MQ135 (滑动滤波) ---
  data.mq135Raw    = readAdcFiltered(PIN_MQ135, mq135Window);
  data.mq135Voltage = data.mq135Raw * (3.3f / 4095.0f);

  // --- 光敏 (滑动滤波) ---
  data.lightRaw = readAdcFiltered(PIN_PHOTORES, lightWindow);
  data.doorOpen = (data.lightRaw > ALARM_LIGHT_RAW);

  // --- 摇杆 ---
  data.joyX       = analogRead(PIN_JOYSTICK_X);
  data.joyY       = analogRead(PIN_JOYSTICK_Y);
  data.joyPressed = (digitalRead(PIN_JOYSTICK_SW) == LOW);

  // 保存快照
  latestData = data;
  return data;
}

// ============================================================
// 获取最近一次快照
// ============================================================
SensorData getLatestSensorData() {
  return latestData;
}

// ============================================================
// 内部：HC-SR04 超声波测距（中位数滤波）
// 返回距离 cm，异常返回 -1
// ============================================================
static float readUltrasonic() {
  const int samples = ULTRASONIC_SAMPLES;
  float distances[samples];

  for (int i = 0; i < samples; i++) {
    // 发送 10μs 高电平触发信号
    digitalWrite(PIN_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(PIN_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);

    // 读取 Echo 高电平持续时间 (μs)
    long duration = pulseIn(PIN_ECHO, HIGH, 50000UL); // 50ms 超时 (~8m)
    if (duration == 0) {
      distances[i] = -1;
    } else {
      distances[i] = duration * 0.034f / 2.0f; // 声速 340m/s
    }
  }

  // 冒泡排序取中位数
  for (int i = 0; i < samples - 1; i++) {
    for (int j = 0; j < samples - 1 - i; j++) {
      if (distances[j] > distances[j + 1]) {
        float tmp = distances[j];
        distances[j] = distances[j + 1];
        distances[j + 1] = tmp;
      }
    }
  }
  return distances[samples / 2];
}

// ============================================================
// 内部：滑动窗口平均滤波
// ============================================================
static float slidingAverage(uint16_t* window, uint16_t newVal) {
  window[filterIndex] = newVal;
  filterIndex = (filterIndex + 1) % FILTER_WINDOW_SIZE;
  if (filterIndex == 0) filterFilled = true;

  uint8_t count = filterFilled ? FILTER_WINDOW_SIZE : filterIndex;
  if (count == 0) count = 1;

  uint32_t sum = 0;
  for (uint8_t i = 0; i < count; i++) {
    sum += window[i];
  }
  return (float)sum / count;
}

// ============================================================
// 内部：读取 ADC 并执行滑动滤波，返回滤波后值
// ============================================================
static uint16_t readAdcFiltered(uint8_t pin, uint16_t* window) {
  uint16_t raw = analogRead(pin);
  return (uint16_t)slidingAverage(window, raw);
}
