# ESP32-IDF-Monitor — 3D打印监测终端

基于 ESP-IDF v5.5.1 的嵌入式多传感器监测系统，带 Web 仪表盘和阈值在线调整功能。

## 硬件接线

| 外设 | GPIO | 说明 |
|------|------|------|
| OLED SSD1306 | SDA=21, SCL=22 | I2C 位脉冲驱动 (0x3C) |
| DHT11 | 15 | 温湿度 |
| DS18B20 | 4 | 机身/热端温度 (占位) |
| HC-SR04 | TRIG=14, ECHO=25 | 超声波测距 |
| MQ135 | ADC1_CH6 (GPIO34) | 空气质量 |
| 光敏 | ADC1_CH7 (GPIO35) | 仓门状态（ADC越低越亮=门开） |
| 摇杆 | X=ADC1_CH4(32), Y=ADC1_CH5(33), SW=13 | OLED 菜单导航 |
| 蜂鸣器 | 26 | 报警 |
| LED | 27 | 报警指示 |

## Web Dashboard

设备启动后自动连接 WiFi（STA 模式），注册 mDNS 并启动 HTTP Server。

### 访问方式

- **局域网浏览器**: `http://esp32-monitor.local`（手机/Mac/Linux）
- **Windows**: 直接用 IP 地址访问（OLED 主页底部显示）
- **串口日志**: 启动时打印 IP 地址

### REST API

| 方法 | 路径 | 说明 |
|------|------|------|
| GET | `/` | 仪表盘 HTML 页面 |
| GET | `/api/sensors` | 实时传感器数据 JSON |
| GET | `/api/thresholds` | 当前报警阈值 JSON |
| POST | `/api/thresholds` | 更新阈值（JSON body，部分更新） |

#### `/api/sensors` 响应示例

```json
{
  "dht_temp": 23.0, "dht_humi": 64.0, "dht_ok": true,
  "ds_temp": 23.5, "ds_ok": true,
  "dist_cm": 15.2, "ultra_ok": true,
  "mq135_raw": 166, "light_raw": 4095,
  "alarm": 0, "alarm_reason": ""
}
```

`alarm`: 0=正常, 1=警告, 2=严重。`alarm_reason`: 报警原因（ESP32 直接计算）。

#### `/api/thresholds` 响应示例

```json
{
  "dist_cm": 10.0, "mq135_raw": 2500,
  "humi_pct": 65.0, "temp_c": 40.0,
  "body_c": 60.0, "light_raw": 3500
}
```

#### POST `/api/thresholds` 请求

```json
{"dist_cm": 15.0, "mq135_raw": 2000}
```

仅发送需修改的字段即可，保存后立即生效并持久化到 NVS（断电不丢失）。

## 报警逻辑

| 级别 | 条件 | 默认阈值 | 说明 |
|------|------|----------|------|
| CRIT | 超声波距离 < dist_cm | 10 cm | 物体过近 |
| CRIT | MQ135 ≥ mq135_raw | 2500 | 有毒气体 |
| WARN | DHT湿度 ≥ humi_pct | 65% | 湿度过高 |
| WARN | DHT温度 ≥ temp_c | 40°C | 温度过高 |
| WARN | DS18B20 ≥ body_c | 60°C | 热端过热 |
| WARN | 光敏ADC < light_raw | 3500 | 仓门打开 |

**光敏传感器反向逻辑**: ADC 值越低表示光照越强（门开），低于阈值触发报警。

**报警消除**: 条件恢复后蜂鸣器/LED 自动关闭。

## WiFi 配置

修改 `main/config.h` 中的 WiFi 信息：

```c
#define WIFI_SSID        "你的WiFi名称"
#define WIFI_PASS        "你的WiFi密码"
#define MDNS_NAME        "esp32-monitor"    // .local 域名
```

## 构建与烧录

```bash
cd ESP32-IDF-Monitor
idf.py build flash monitor
```

## 项目结构

```
ESP32-IDF-Monitor/
├── main/
│   ├── main.c          — 主循环：传感器采集 + 报警 + Web发布
│   ├── sensors.c/h     — 传感器数据采集 (SensorData 结构体)
│   ├── display.c/h     — OLED 显示 + 摇杆导航 (6页菜单)
│   ├── alarm.c/h       — 报警逻辑 + 运行时阈值 + NVS 持久化
│   ├── web_server.c/h  — WiFi STA + mDNS + HTTP Server + 仪表盘 HTML
│   ├── config.h        — GPIO/阈值/WiFi 配置
│   ├── CMakeLists.txt  — 编译依赖
│   └── idf_component.yml — 托管组件依赖 (espressif/mdns)
└── sdkconfig           — ESP-IDF 配置
```
