#include "sensor_manager.h"
#include "config.h"

// 传感器库
#include <OneWire.h>
#include <DallasTemperature.h>

// ============================================================
// DHT11 驱动 (ESP32 Arduino 精简版)
// 脉冲宽度法: 测量高电平持续时长判 bit 0/1
// ============================================================
#define DHT11_TO_US 200
#define DHT11_THR_US 45

static void dht11_pin_out() { pinMode(PIN_DHT11, OUTPUT); }
static void dht11_pin_in()  { pinMode(PIN_DHT11, INPUT_PULLUP); }

static bool dht11_wait_for(int level, int to_us) {
  unsigned long m = micros();
  while (digitalRead(PIN_DHT11) == level)
    if (micros() - m > (unsigned)to_us) return false;
  return true;
}

static int dht11_measure_high_us() {
  unsigned long m = micros();
  while (digitalRead(PIN_DHT11) == 1)
    if (micros() - m > 200) return 200;
  return (int)(micros() - m);
}

static bool dht11_reset() {
  dht11_pin_out();
  digitalWrite(PIN_DHT11, LOW);
  delay(20);
  digitalWrite(PIN_DHT11, HIGH);
  delayMicroseconds(40);
  dht11_pin_in();

  if (digitalRead(PIN_DHT11) != 0) return false;
  // 等传感器响应
  portDISABLE_INTERRUPTS();
  bool ok = dht11_wait_for(0, DHT11_TO_US) && dht11_wait_for(1, 100);
  portENABLE_INTERRUPTS();
  return ok;
}

static bool dht11_read_byte(uint8_t* out) {
  *out = 0;
  for (int i = 7; i >= 0; i--) {
    // 等低电平结束 (50µs)
    if (!dht11_wait_for(0, DHT11_TO_US)) return false;
    // 测高电平宽度
    int w = dht11_measure_high_us();
    if (w >= 200) return false;
    if (w > DHT11_THR_US) *out |= (1 << i);
  }
  return true;
}

static bool dht11_read_raw(uint8_t* buf) {
  memset(buf, 0, 5);
  if (!dht11_reset()) return false;
  for (int j = 0; j < 5; j++)
    if (!dht11_read_byte(&buf[j])) return false;
  // 拒绝全零数据
  if (buf[0]==0 && buf[1]==0 && buf[2]==0 && buf[3]==0) return false;
  // 校验
  return (buf[0] + buf[1] + buf[2] + buf[3]) == buf[4];
}

static bool readDHT11(float* temp, float* humi) {
  uint8_t buf[5];
  if (!dht11_read_raw(buf)) return false;
  *humi = buf[0];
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
static unsigned long lastDhtRead    = 0;  // DHT11 采样间隔 ≥2s
static unsigned long lastDsRead     = 0;  // DS18B20 转换需 750ms
static float         lastDistance   = 0;
static float         lastDhtTemp    = 0, lastDhtHumi = 0;
static float         lastDsTemp     = 0;
static bool          ultraValid     = false;
static bool          dhtCached      = false;
static bool          dsCached       = false;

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
  // DHT11 — 上拉 + 1秒上电稳定
  dht11_pin_in();
  delay(1000);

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

  // --- DHT11 (脉冲宽度法, 3次重试, 打印原始字节) ---
  Serial.printf("[Health] DHT11 @ GPIO%d: ", PIN_DHT11);
  float h = NAN, t = NAN;
  uint8_t raw[5] = {0};
  for (int retry = 0; retry < 3; retry++) {
    delay(250);
    if (dht11_read_raw(raw)) {
      h = raw[0]; t = raw[2]; break;
    }
    if (retry < 2) Serial.print(".");
  }
  Serial.printf("raw=[%02X %02X %02X %02X %02X] ", raw[0],raw[1],raw[2],raw[3],raw[4]);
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

  unsigned long now = millis();

  // --- DHT11 (≥2s 间隔, 符合数据手册) ---
  if (now - lastDhtRead >= 2000) {
    float h = NAN, t = NAN;
    // 只在真正读取时用 retry + delay
    for (int retry = 0; retry < 2; retry++) {
      if (retry > 0) delay(250);  // 第一次不用等
      if (readDHT11(&t, &h)) break;
    }
    if (!isnan(h) && !isnan(t)) {
      lastDhtTemp = t; lastDhtHumi = h; dhtCached = true;
    } else {
      dhtCached = false;
    }
    lastDhtRead = now;
  }
  data.dhtTemp = lastDhtTemp; data.dhtHumidity = lastDhtHumi; data.dhtValid = dhtCached;

  // --- DS18B20 (≥1s 间隔, 12-bit 转换需 750ms) ---
  if (now - lastDsRead >= 1000) {
    ds18b20.requestTemperatures();
    float bodyT = ds18b20.getTempCByIndex(0);
    if (bodyT != DEVICE_DISCONNECTED_C && bodyT > -55.0f) {
      lastDsTemp = bodyT; dsCached = true;
    } else {
      dsCached = false;
    }
    lastDsRead = now;
  }
  data.bodyTemp = lastDsTemp; data.dsValid = dsCached;

  // --- HC-SR04 超声波 (受间隔限制) ---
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
