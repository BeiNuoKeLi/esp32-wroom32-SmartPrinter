#ifndef CONFIG_H
#define CONFIG_H

// ============================================================
// 项目：ESP32 多维度 3D 打印智能监测终端
// 文件：config.h - 全局引脚映射、阈值、采样周期
// ============================================================

// -------------------- WiFi 配置 --------------------
#define WIFI_SSID           "BeiNuoKeLi_Mi"       // 路由器 SSID（留空则直接启动 AP 模式）
#define WIFI_PASSWORD       "BEINUOKELI"           // 路由器密码
#define AP_SSID             "ESP32-Monitor"       // AP 模式热点名
#define AP_PASSWORD         "12345678"            // AP 模式密码（至少 8 位）
#define MDNS_HOSTNAME       "esp32-monitor"       // mDNS 广播域名 → esp32-monitor.local

// -------------------- 引脚映射表 --------------------
// OLED 显示屏 (I2C)
#define PIN_OLED_SDA        21
#define PIN_OLED_SCL        22

// MQ135 气敏传感器 (模拟输入 ADC1_CH6)
#define PIN_MQ135           34

// 光敏电阻传感器 (模拟输入 ADC1_CH7)
#define PIN_PHOTORES        35

// KY-023 双轴摇杆
#define PIN_JOYSTICK_X      32    // VRx 模拟输入 ADC1_CH4
#define PIN_JOYSTICK_Y      33    // VRy 模拟输入 ADC1_CH5
#define PIN_JOYSTICK_SW     13    // SW 数字输入（启用内部上拉）

// HC-SR04 超声波测距
#define PIN_TRIG            14    // 触发信号
#define PIN_ECHO            25    // 回波信号

// 有源蜂鸣器
#define PIN_BUZZER          26    // PWM / 数字输出

// LED 指示灯
#define PIN_LED             27    // 数字输出

// DS18B20 防水温度探头 (单总线，需外接 4.7kΩ 上拉电阻)
#define PIN_DS18B20         4

// DHT11 温湿度传感器 (单总线)
#define PIN_DHT11           16

// -------------------- 报警阈值 --------------------
// 超声波防撞：热床距离安全阈值 (cm)，低于此值触发告警
#define ALARM_DISTANCE_CM       10.0f
// 滞回恢复阈值 (cm)，高于此值解除告警
#define ALARM_DISTANCE_RECOVER  13.0f

// MQ135 空气质量：模拟读数阈值 (0~4095)，ADC 原始值超阈值告警
#define ALARM_MQ135_RAW         2500
#define ALARM_MQ135_RECOVER     2000

// DHT11 湿度：防潮仓湿度上限 (%RH)
#define ALARM_HUMIDITY_PCT      65.0f
#define ALARM_HUMIDITY_RECOVER  55.0f

// DHT11 温度：防潮仓温度上限 (℃)
#define ALARM_TEMP_C            40.0f
#define ALARM_TEMP_RECOVER      35.0f

// DS18B20 机身温度上限 (℃)
#define ALARM_BODY_TEMP_C       60.0f
#define ALARM_BODY_TEMP_RECOVER 50.0f

// 光敏：仓门开合阈值 (0~4095)，ADC 读数高于此值判定为开门（暗箱进光，光敏模块输出升高）
// 你的光敏在室内光下 raw=4095，阈值需调高避免误报
#define ALARM_LIGHT_RAW         3500
#define ALARM_LIGHT_RECOVER     2500

// -------------------- 采样与时间参数 --------------------
#define SENSOR_SAMPLE_INTERVAL_MS   500   // 传感器轮询间隔 (ms)
#define ULTRASONIC_INTERVAL_MS      60    // 超声波触发间隔 (ms)，防止回声干扰
#define DISPLAY_REFRESH_INTERVAL_MS 200   // OLED 刷新间隔 (ms)
#define WEB_PUSH_INTERVAL_MS        1000  // SSE 推送间隔 (ms)
// ALARM_CHECK_INTERVAL_MS 不再使用——报警判别随 SENSOR_SAMPLE_INTERVAL_MS 一起执行

// 滑动滤波窗口大小
#define FILTER_WINDOW_SIZE          5     // MQ135 / 光敏 滑动平均窗口
#define ULTRASONIC_SAMPLES          3     // 超声波中位数采样次数

// 摇杆参数
// 你的摇杆当前读数 X≈2600 Y≈2685, 中心≠1860 — 先加大死区防误触, 后续校准
#define JOYSTICK_DEADZONE           800   // 摇杆死区 (临时加大)
#define JOYSTICK_CENTER             2300  // 摇杆近似中值 (根据实际读数调整)
#define JOYSTICK_HOLD_DELAY_MS      400   // 按住不松手视为"持续滚动"所需时间 (ms)
#define JOYSTICK_REPEAT_RATE_MS     150   // 持续滚动时的重复间隔 (ms)

// 蜂鸣器 PWM 参数
#define BUZZER_FREQ_ALARM           2000  // 告警音调 (Hz)
#define BUZZER_FREQ_WARN            800   // 警告音调 (Hz)
#define BUZZER_CHANNEL              0     // LEDC 通道
#define BUZZER_RESOLUTION           8     // 8 位分辨率

// LED 闪烁模式
#define LED_BLINK_ALARM_MS          150   // 急促闪烁间隔
#define LED_BLINK_WARN_MS           500   // 慢闪间隔

// -------------------- Web 服务器 --------------------
#define HTTP_PORT                   80
#define SSE_PATH                   "/events"

#endif // CONFIG_H
