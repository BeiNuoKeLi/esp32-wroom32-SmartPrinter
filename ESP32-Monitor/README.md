# ESP32 多维度 3D 打印智能监测终端 v1.0

基于 ESP32 WROOM-32 的物联网智能监测终端，专为 3D 打印机工作环境设计。集成五路传感器、OLED 摇杆菜单、声光报警和 Web 实时仪表盘。

---

## 硬件接线对照表

| 模块 | 模块引脚 | ESP32 引脚 | 说明 |
|------|---------|-----------|------|
| **OLED 0.96"** | SDA | GPIO 21 | I2C 数据 |
| | SCL | GPIO 22 | I2C 时钟 |
| | VCC | 3.3V | |
| | GND | GND | |
| **KY-023 摇杆** | VRx | GPIO 32 | X 轴 模拟 ADC1_CH4 |
| | VRy | GPIO 33 | Y 轴 模拟 ADC1_CH5 |
| | SW | GPIO 13 | 按键（内部上拉） |
| | VCC | 3.3V | |
| | GND | GND | |
| **HC-SR04 超声波** | Trig | GPIO 14 | 触发信号 |
| | Echo | GPIO 25 | **需 1kΩ/2kΩ 分压电路** — 回波 5V→3.3V |
| | VCC | 5V | |
| | GND | GND | |
| **DHT11 温湿度** | Data | GPIO 16 | 单总线 **需 4.7kΩ 上拉到 3.3V** |
| | VCC | 3.3V | |
| | GND | GND | |
| **DS18B20 温度探头** | DQ | GPIO 4 | **需接 4.7kΩ 上拉电阻到 3.3V** |
| | VCC | 3.3V | |
| | GND | GND | |
| **MQ135 气敏传感器** | AO | GPIO 34 | 模拟 ADC1_CH6 |
| | VCC | 5V | |
| | GND | GND | |
| **光敏电阻模块** | AO | GPIO 35 | 模拟 ADC1_CH7 |
| | VCC | 3.3V | |
| | GND | GND | |
| **有源蜂鸣器** | + | GPIO 26 | PWM 控制 |
| | - | GND | |
| **LED 指示灯** | 正极 | GPIO 27 | 串联 220Ω 限流电阻 |
| | 负极 | GND | |

> ⚠️ **重要提醒**：DS18B20 的数据线（DQ）必须并联一个 **4.7kΩ 上拉电阻**到 3.3V，否则无法正常读数！

---

## Arduino IDE 库依赖

| 库名 | 用途 | 安装关键词 |
|------|------|-----------|
| **DallasTemperature** | DS18B20 温度传感器 | `DallasTemperature` |
| **OneWire** | 单总线协议 | `OneWire` |
| **ESPAsyncWebServer** | 异步 Web 服务器 | `ESPAsyncWebServer` |
| **Async TCP** (by ESP32Async, v3.4+) | ESP32 异步 TCP (Core 3.x 兼容) | `Async TCP` |

> ⚠️ ESP32 Arduino Core 3.x 需要 **Async TCP v3.4.10+**（by ESP32Async），旧版 AsyncTCP v1.x 会导致 `tcp_alloc` 崩溃。OLED 和 DHT11 使用自定义驱动，无需额外库。

---

## 编译烧录步骤

### 1. 安装 ESP32 开发板支持

1. 打开 Arduino IDE → 文件 → 首选项
2. 在「附加开发板管理器网址」中添加：
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
3. 工具 → 开发板 → 开发板管理器 → 搜索 `esp32` → 安装 **ESP32 by Espressif Systems**

### 2. 配置开发板

- 工具 → 开发板 → `ESP32 Dev Module`
- Flash Size: `4MB`
- Partition Scheme: `Default 4MB with spiffs`
- Upload Speed: `115200`（稳定，高速模式可能导致烧录失败）
- 端口: 选择 ESP32 对应的 COM 口

### 3. 修改 WiFi 配置

打开 `config.h`，将以下两行修改为你的实际 WiFi 信息：
```cpp
#define WIFI_SSID           "你的WiFi名"
#define WIFI_PASSWORD       "你的WiFi密码"
```
修改为你实际的路由器 SSID 和密码即可。若 SSID 留空或填入 `"YOUR_WIFI_SSID"`（默认占位符），设备将跳过 STA 连接、自动启动 AP 模式（热点名：`ESP32-Monitor`，密码：`12345678`）。

### 4. 编译并烧录

1. 点击「上传」按钮（→ 箭头）
2. 等待编译完成
3. 烧录成功后打开串口监视器（波特率 115200）

---

## 使用说明

### 本地操作（OLED + 摇杆）

| 操作 | 功能 |
|------|------|
| 摇杆 **上推 / 右推** | 下一页 |
| 摇杆 **下推 / 左推** | 上一页 / 返回 |
| 摇杆 **按下 (SW)** | 进入详情 / 返回主页 |

页面顺序：主页 → DHT11 详情 → DS18B20 详情 → 超声波详情 → MQ135 详情 → 光敏详情 → 告警状态 → 循环

### Web 仪表盘访问

1. **STA 模式**（连接路由器）：浏览器输入 `http://esp32-monitor.local/`
2. **AP 模式**（自建热点）：
   - 手机/电脑连接 WiFi `ESP32-Monitor`（密码 `12345678`）
   - 浏览器输入 `http://192.168.4.1/`
3. 仪表盘自动通过 SSE 实时刷新，无需手动刷新页面

### 告警行为

| 级别 | 触发条件 | 蜂鸣器 | LED |
|------|---------|--------|-----|
| **紧急** | 超声波距离过近 / MQ135 超标 | 高频急促鸣叫 | 快速闪烁 |
| **警告** | 温湿度超标 / 机身过热 / 仓门打开 | 低频间断鸣叫 | 慢速闪烁 |
| 正常 | 无 | 静音 | 熄灭 |

---

## 项目结构

```
ESP32-WROOM-32-FOR-zwl/
├── .gitignore
└── ESP32-Monitor/              # Arduino IDE 项目（.ino 需存于同名文件夹）
    ├── ESP32-Monitor.ino        # 主入口 + 分时调度
    ├── config.h                 # 全局配置（引脚/阈值/WiFi）
    ├── sensor_manager.h/.cpp    # 5 路传感器驱动封装
    ├── alarm_manager.h/.cpp     # 报警判断 + 蜂鸣器/LED 控制
    ├── display_ui.h/.cpp        # OLED 菜单 + 摇杆交互
    ├── web_dashboard.h/.cpp     # WiFi/mDNS/SSE 仪表盘
    └── README.md                # 本文件
```

---

## 技术特性

- 所有模拟信号绑定 ADC1 通道（GPIO 32/33/34/35），WiFi 开启时 ADC 正常工作
- 严格避开启动冲突引脚（0, 2, 5, 12, 15）
- 传感器内置滑动滤波（窗口 5）+ 超声波中位数滤波（3 次采样）
- 报警滞回防抖，消除阈值边界反复触发
- Web 采用 SSE 推送而非轮询，减轻 ESP32 和浏览器负载
- WiFi STA 优先 → AP 降级，确保任何环境可访问
- 硬件看门狗 5 秒自动复位
