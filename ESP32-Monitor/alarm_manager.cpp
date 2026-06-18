#include "alarm_manager.h"
#include "config.h"

// ============================================================
// 内部状态
// ============================================================
static AlarmState   currentAlarm = { ALARM_NONE, 0, false, false };

// 滞回防抖标志（每个来源独立）
static bool distHyst  = false;  // 超声波告警已触发
static bool mqHyst    = false;  // MQ135 告警已触发
static bool humHyst   = false;  // 湿度告警已触发
static bool tempHyst  = false;  // 温度告警已触发
static bool bodyHyst  = false;  // 机身温度告警已触发
static bool doorHyst  = false;  // 仓门告警已触发

// 蜂鸣器 / LED 闪烁计时
static unsigned long lastBuzzerToggle = 0;
static unsigned long lastLedToggle    = 0;
static bool          buzzerState      = false;

// ============================================================
// 初始化报警子系统
// ============================================================
void initAlarm() {
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);

  // 蜂鸣器用 LEDC PWM (ESP32 Arduino Core 3.x API)
  ledcAttachChannel(PIN_BUZZER, BUZZER_FREQ_ALARM, BUZZER_RESOLUTION, BUZZER_CHANNEL);
  ledcWriteChannel(BUZZER_CHANNEL, 0);

  Serial.println(F("[AlarmManager] 报警子系统已初始化"));
}

// ============================================================
// 带滞回的阈值检查辅助函数
// ============================================================
static bool checkWithHysteresis(float value, float trig, float recover, bool& hystFlag) {
  if (hystFlag) {
    // 已触发，等恢复到恢复阈值才解除
    hystFlag = !(value <= recover);
  } else {
    // 未触发，检查是否超过触发阈值
    hystFlag = (value >= trig);
  }
  return hystFlag;
}

static bool checkWithHysteresisRev(float value, float trig, float recover, bool& hystFlag) {
  // 反向滞回：value 低于触发阈值告警（如超声波距离）
  if (hystFlag) {
    hystFlag = !(value >= recover);
  } else {
    hystFlag = (value <= trig);
  }
  return hystFlag;
}

static bool checkMqHysteresis(uint16_t value, uint16_t trig, uint16_t recover, bool& hystFlag) {
  if (hystFlag) {
    hystFlag = !(value <= recover);
  } else {
    hystFlag = (value >= trig);
  }
  return hystFlag;
}

// ============================================================
// 更新告警状态
// ============================================================
void updateAlarm(const SensorData& data) {
  uint8_t  sources = 0;
  AlarmLevel maxLevel = ALARM_NONE;

  // --- 超声波防撞（关键告警） ---
  if (data.ultraValid) {
    bool alarm = checkWithHysteresisRev(data.distanceCm,
                                        ALARM_DISTANCE_CM,
                                        ALARM_DISTANCE_RECOVER,
                                        distHyst);
    if (alarm) {
      sources |= SRC_DISTANCE;
      maxLevel = ALARM_CRITICAL; // 碰撞风险 → 最高级别
    }
  }

  // --- MQ135 空气质量 ---
  if (checkMqHysteresis(data.mq135Raw, ALARM_MQ135_RAW, ALARM_MQ135_RECOVER, mqHyst)) {
    sources |= SRC_MQ135;
    if (maxLevel < ALARM_CRITICAL) maxLevel = ALARM_CRITICAL; // 毒气 → 最高级别
  }

  // --- DHT11 湿度 ---
  if (data.dhtValid) {
    if (checkWithHysteresis(data.dhtHumidity, ALARM_HUMIDITY_PCT,
                            ALARM_HUMIDITY_RECOVER, humHyst)) {
      sources |= SRC_HUMIDITY;
      if (maxLevel < ALARM_WARN) maxLevel = ALARM_WARN;
    }
  }

  // --- DHT11 温度 ---
  if (data.dhtValid) {
    if (checkWithHysteresis(data.dhtTemp, ALARM_TEMP_C,
                            ALARM_TEMP_RECOVER, tempHyst)) {
      sources |= SRC_TEMP;
      if (maxLevel < ALARM_WARN) maxLevel = ALARM_WARN;
    }
  }

  // --- DS18B20 机身温度 ---
  if (data.dsValid) {
    if (checkWithHysteresis(data.bodyTemp, ALARM_BODY_TEMP_C,
                            ALARM_BODY_TEMP_RECOVER, bodyHyst)) {
      sources |= SRC_BODY_TEMP;
      if (maxLevel < ALARM_WARN) maxLevel = ALARM_WARN;
    }
  }

  // --- 光敏（仓门打开） ---
  if (data.doorOpen) {
    // 开门无滞回（实时状态），但保持已触发标志
    doorHyst = true;
    sources |= SRC_DOOR;
    if (maxLevel < ALARM_WARN) maxLevel = ALARM_WARN;
  } else {
    doorHyst = false;
  }

  // 更新状态
  currentAlarm.level   = maxLevel;
  currentAlarm.sources = sources;

  // --- 蜂鸣器 / LED 时序控制 ---
  unsigned long now = millis();
  uint16_t blinkInterval;

  if (maxLevel == ALARM_CRITICAL) {
    blinkInterval = LED_BLINK_ALARM_MS;
    ledcWriteTone(PIN_BUZZER, BUZZER_FREQ_ALARM);
  } else if (maxLevel == ALARM_WARN) {
    blinkInterval = LED_BLINK_WARN_MS;
    ledcWriteTone(PIN_BUZZER, BUZZER_FREQ_WARN);
  } else {
    // 正常：关闭蜂鸣器和 LED
    ledcWriteChannel(BUZZER_CHANNEL, 0);
    digitalWrite(PIN_LED, LOW);
    currentAlarm.beeping = false;
    currentAlarm.ledOn   = false;
    buzzerState = false;
    return;
  }

  // 有告警时：以占空比闪烁
  uint16_t halfInterval = blinkInterval / 2;
  if (now - lastLedToggle >= halfInterval) {
    buzzerState = !buzzerState;
    lastLedToggle = now;

    if (buzzerState) {
      digitalWrite(PIN_LED, HIGH);
      ledcWriteChannel(BUZZER_CHANNEL, 128); // 50% 占空比
    } else {
      digitalWrite(PIN_LED, LOW);
      ledcWriteChannel(BUZZER_CHANNEL, 0);
    }
  }

  currentAlarm.beeping = buzzerState;
  currentAlarm.ledOn   = buzzerState;
}

// ============================================================
// 获取当前告警状态
// ============================================================
AlarmState getAlarmState() {
  return currentAlarm;
}
