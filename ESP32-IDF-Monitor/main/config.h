#pragma once

// OLED SSD1306 I2C
#define OLED_SDA         21
#define OLED_SCL         22
#define OLED_ADDR        0x3C
#define OLED_I2C_PORT    I2C_NUM_0
#define OLED_I2C_FREQ    100000

// DHT11
#define DHT11_GPIO       15

// DS18B20
#define DS18B20_GPIO     4

// HC-SR04
#define TRIG_GPIO        14
#define ECHO_GPIO        25

// MQ135
#define MQ135_ADC        ADC1_CHANNEL_6  // GPIO34

// 光敏
#define LIGHT_ADC        ADC1_CHANNEL_7  // GPIO35

// 摇杆 (ESP32 12-bit ADC, 0-4095, 参考 Arduino rocker.ino CENTER=512/1024 → 约 2048/4096)
// 实际中心值以串口调试输出为准, 请根据 "摇杆[#N] X=... Y=..." 日志调整
#define JOY_X_ADC        ADC1_CHANNEL_4  // GPIO32
#define JOY_Y_ADC        ADC1_CHANNEL_5  // GPIO33
#define JOY_SW_GPIO      13
#define JOY_CENTER       2650
#define JOY_DEADZONE     350
#define JOY_HOLD_MS      400   // 摇杆长按重复间隔

// 蜂鸣器 + LED
#define BUZZER_GPIO      26
#define LED_GPIO         27

// WiFi
#define WIFI_SSID        "Stephen Yu"
#define WIFI_PASS        "123456789987654321"
#define MDNS_NAME        "esp32-monitor"
#define WIFI_MAX_RETRY   10

// Web Server
#define WEB_SERVER_PORT  80

// 报警默认阈值 (出厂值, 可通过 Web 面板运行时修改并持久化到 NVS)
#define ALARM_DEFAULT_DIST_CM     10.0f
#define ALARM_DEFAULT_MQ135_RAW   2500
#define ALARM_DEFAULT_HUMI_PCT    65.0f
#define ALARM_DEFAULT_TEMP_C      40.0f
#define ALARM_DEFAULT_BODY_C      60.0f
#define ALARM_DEFAULT_LIGHT_RAW   3500

// 采样周期
#define SAMPLE_MS         500
#define DISPLAY_MS        200
