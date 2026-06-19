/**
 * @file display.c
 * @brief OLED SSD1306 I2C 裸驱动 (GPIO 位脉冲, 仿照 Arduino display_ui.cpp)
 *        零硬件 I2C 依赖, 和已验证的 Arduino 端完全一致
 */
#include "display.h"
#include "alarm.h"
#include "web_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include <string.h>
#include <stdlib.h>

static const char* TAG = "DISPLAY";

#define SW   128
#define SH   64
#define ADDR 0x3C
#define SDA  OLED_SDA   // GPIO21
#define SCL  OLED_SCL   // GPIO22

static uint8_t s_fb[SW * (SH / 8)];  // 帧缓冲 1024 字节
static bool    s_display_ready = false;

/* ---- GPIO 位脉冲 I2C (完全复制 Arduino) ---- */

static void sda_o(void) { gpio_set_direction(SDA, GPIO_MODE_OUTPUT); }
static void scl_o(void) { gpio_set_direction(SCL, GPIO_MODE_OUTPUT); }
static void sda_i(void) { gpio_set_direction(SDA, GPIO_MODE_INPUT); }
static void sda_h(void) { gpio_set_level(SDA, 1); }
static void sda_l(void) { gpio_set_level(SDA, 0); }
static void scl_h(void) { gpio_set_level(SCL, 1); }
static void scl_l(void) { gpio_set_level(SCL, 0); }
static int  sda_r(void) { return gpio_get_level(SDA); }
static void dly(void)   { esp_rom_delay_us(5); }  // ~100kHz

static void bus_reset(void) {
    sda_o(); scl_o();
    sda_h(); scl_h(); dly();
    for (int i = 0; i < 9; i++) { scl_l(); dly(); scl_h(); dly(); }
    sda_l(); dly();
    scl_h(); dly();
    sda_h(); dly();
}

static void start(void) {
    sda_h(); scl_h(); dly();
    sda_l(); dly();
    scl_l(); dly();
}

static void stop(void) {
    sda_l(); dly();
    scl_h(); dly();
    sda_h(); dly();
}

static bool write_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) sda_h(); else sda_l();
        dly(); scl_h(); dly(); scl_l();
    }
    sda_i(); dly(); scl_h(); dly();
    bool ack = (sda_r() == 0);
    scl_l(); dly(); sda_o();
    return ack;
}

static bool send_cmd(uint8_t c) {
    start();
    bool ok = write_byte(ADDR << 1) && write_byte(0x00) && write_byte(c);
    stop();
    return ok;
}

static bool send_data(const uint8_t* d, int len) {
    start();
    bool ok = write_byte(ADDR << 1) && write_byte(0x40);
    for (int i = 0; i < len && ok; i++) ok = write_byte(d[i]);
    stop();
    return ok;
}

static bool probe(void) {
    start();
    bool ack = write_byte(ADDR << 1);
    stop();
    return ack;
}

/* ---- 6x8 ASCII 字库 (0x20-0x7E) ---- */
static const uint8_t FONT[][6] = {
    {0x00,0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00,0x00},
    {0x00,0x07,0x00,0x07,0x00,0x00},{0x14,0x7F,0x14,0x7F,0x14,0x00},
    {0x24,0x2A,0x7F,0x2A,0x12,0x00},{0x23,0x13,0x08,0x64,0x62,0x00},
    {0x36,0x49,0x55,0x22,0x50,0x00},{0x00,0x05,0x03,0x00,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00,0x00},{0x00,0x41,0x22,0x1C,0x00,0x00},
    {0x08,0x2A,0x1C,0x2A,0x08,0x00},{0x08,0x08,0x3E,0x08,0x08,0x00},
    {0x00,0x50,0x30,0x00,0x00,0x00},{0x08,0x08,0x08,0x08,0x08,0x00},
    {0x00,0x60,0x60,0x00,0x00,0x00},{0x20,0x10,0x08,0x04,0x02,0x00},
    {0x3E,0x51,0x49,0x45,0x3E,0x00},{0x00,0x42,0x7F,0x40,0x00,0x00},
    {0x42,0x61,0x51,0x49,0x46,0x00},{0x21,0x41,0x45,0x4B,0x31,0x00},
    {0x18,0x14,0x12,0x7F,0x10,0x00},{0x27,0x45,0x45,0x45,0x39,0x00},
    {0x3C,0x4A,0x49,0x49,0x30,0x00},{0x01,0x71,0x09,0x05,0x03,0x00},
    {0x36,0x49,0x49,0x49,0x36,0x00},{0x06,0x49,0x49,0x29,0x1E,0x00},
    {0x00,0x36,0x36,0x00,0x00,0x00},{0x00,0x56,0x36,0x00,0x00,0x00},
    {0x00,0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14,0x00},
    {0x41,0x22,0x14,0x08,0x00,0x00},{0x02,0x01,0x51,0x09,0x06,0x00},
    {0x32,0x49,0x79,0x41,0x3E,0x00},{0x7E,0x11,0x11,0x11,0x7E,0x00},
    {0x7F,0x49,0x49,0x49,0x36,0x00},{0x3E,0x41,0x41,0x41,0x22,0x00},
    {0x7F,0x41,0x41,0x22,0x1C,0x00},{0x7F,0x49,0x49,0x49,0x41,0x00},
    {0x7F,0x09,0x09,0x01,0x01,0x00},{0x3E,0x41,0x41,0x51,0x32,0x00},
    {0x7F,0x08,0x08,0x08,0x7F,0x00},{0x00,0x41,0x7F,0x41,0x00,0x00},
    {0x20,0x40,0x41,0x3F,0x01,0x00},{0x7F,0x08,0x14,0x22,0x41,0x00},
    {0x7F,0x40,0x40,0x40,0x40,0x00},{0x7F,0x02,0x04,0x02,0x7F,0x00},
    {0x7F,0x04,0x08,0x10,0x7F,0x00},{0x3E,0x41,0x41,0x41,0x3E,0x00},
    {0x7F,0x09,0x09,0x09,0x06,0x00},{0x3E,0x41,0x51,0x21,0x5E,0x00},
    {0x7F,0x09,0x19,0x29,0x46,0x00},{0x46,0x49,0x49,0x49,0x31,0x00},
    {0x01,0x01,0x7F,0x01,0x01,0x00},{0x3F,0x40,0x40,0x40,0x3F,0x00},
    {0x1F,0x20,0x40,0x20,0x1F,0x00},{0x7F,0x20,0x18,0x20,0x7F,0x00},
    {0x63,0x14,0x08,0x14,0x63,0x00},{0x03,0x04,0x78,0x04,0x03,0x00},
    {0x61,0x51,0x49,0x45,0x43,0x00},{0x00,0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20,0x00},{0x41,0x41,0x7F,0x00,0x00,0x00},
    {0x04,0x02,0x01,0x02,0x04,0x00},{0x40,0x40,0x40,0x40,0x40,0x00},
    {0x00,0x01,0x02,0x04,0x00,0x00},{0x20,0x54,0x54,0x54,0x78,0x00},
    {0x7F,0x48,0x44,0x44,0x38,0x00},{0x38,0x44,0x44,0x44,0x20,0x00},
    {0x38,0x44,0x44,0x48,0x7F,0x00},{0x38,0x54,0x54,0x54,0x18,0x00},
    {0x08,0x7E,0x09,0x01,0x02,0x00},{0x08,0x14,0x54,0x54,0x3C,0x00},
    {0x7F,0x08,0x04,0x04,0x78,0x00},{0x00,0x44,0x7D,0x40,0x00,0x00},
    {0x20,0x40,0x44,0x3D,0x00,0x00},{0x00,0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00,0x00},{0x7C,0x04,0x18,0x04,0x78,0x00},
    {0x7C,0x08,0x04,0x04,0x78,0x00},{0x38,0x44,0x44,0x44,0x38,0x00},
    {0x7C,0x14,0x14,0x14,0x08,0x00},{0x08,0x14,0x14,0x18,0x7C,0x00},
    {0x7C,0x08,0x04,0x04,0x08,0x00},{0x48,0x54,0x54,0x54,0x20,0x00},
    {0x04,0x3F,0x44,0x40,0x20,0x00},{0x3C,0x40,0x40,0x20,0x7C,0x00},
    {0x1C,0x20,0x40,0x20,0x1C,0x00},{0x3C,0x40,0x30,0x40,0x3C,0x00},
    {0x44,0x28,0x10,0x28,0x44,0x00},{0x0C,0x50,0x50,0x50,0x3C,0x00},
    {0x44,0x64,0x54,0x4C,0x44,0x00},{0x00,0x08,0x36,0x41,0x00,0x00},
    {0x00,0x00,0x7F,0x00,0x00,0x00},{0x00,0x41,0x36,0x08,0x00,0x00},
    {0x08,0x04,0x08,0x10,0x08,0x00},
};

/* ---- 帧缓冲绘图 (同 Arduino) ---- */

static void pixel(int x, int y, bool on) {
    if ((unsigned)x >= SW || (unsigned)y >= SH) return;
    if (on) s_fb[x + (y >> 3) * SW] |=  (1 << (y & 7));
    else    s_fb[x + (y >> 3) * SW] &= ~(1 << (y & 7));
}

static void pchar(int x, int y, char c) {
    if (c < 0x20 || c > 0x7E) c = 0x20;
    const uint8_t* g = FONT[c - 0x20];
    for (int col = 0; col < 6; col++)
        for (int row = 0; row < 8; row++)
            pixel(x + col, y + row, g[col] & (1 << row));
}

static void pstr(int x, int y, const char* s) {
    while (*s) { pchar(x, y, *s++); x += 6; }
}

static void rect(int x, int y, int w, int h, bool on) {
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++)
            pixel(x + dx, y + dy, on);
}

static void cls(void) { memset(s_fb, 0, sizeof(s_fb)); }

/* ---- OLED 刷新 (水平寻址模式, 一次写入全部帧缓冲) ---- */

static void flush(void) {
    // SSD1306 水平寻址模式: 列/页自动递增, 1024 字节一次写完
    send_cmd(0x21); send_cmd(0x00); send_cmd(127);  // 列范围 [0, 127]
    send_cmd(0x22); send_cmd(0x00); send_cmd(7);    // 页范围 [0, 7]
    send_data(s_fb, SW * (SH / 8));                  // 128 × 8 = 1024 字节
}

/* ---- SSD1306 初始化序列 (复制 Arduino oled_init) ---- */

static bool oled_init_seq(void) {
    send_cmd(0xAE);          // Display OFF
    send_cmd(0xD5); send_cmd(0x80);
    send_cmd(0xA8); send_cmd(0x3F);
    send_cmd(0xD3); send_cmd(0x00);
    send_cmd(0x40);
    send_cmd(0xA1);
    send_cmd(0xC8);
    send_cmd(0xDA); send_cmd(0x12);
    send_cmd(0x81); send_cmd(0xCF);
    send_cmd(0xD9); send_cmd(0xF1);
    send_cmd(0xDB); send_cmd(0x40);
    send_cmd(0xA4);
    send_cmd(0xA6);
    send_cmd(0x8D); send_cmd(0x14);
    send_cmd(0xAF);          // Display ON

    // 设置水平寻址模式 (消除逐页刷新闪烁的关键)
    send_cmd(0x20); send_cmd(0x00);

    // 全白测试 (500ms)
    memset(s_fb, 0xFF, sizeof(s_fb));
    send_cmd(0x21); send_cmd(0x00); send_cmd(127);
    send_cmd(0x22); send_cmd(0x00); send_cmd(7);
    bool ok = send_data(s_fb, SW * (SH / 8));
    if (ok) ESP_LOGI(TAG, "全白测试完成, 屏幕应全白 500ms");
    else    ESP_LOGW(TAG, "数据写入有 ACK 失败");
    vTaskDelay(pdMS_TO_TICKS(500));

    // 清屏 → 显示启动信息
    cls();
    pstr(25, 20, "ESP32 Monitor");
    pstr(28, 40, "Booting...");
    flush();
    return ok;
}

/* ---- 公共接口 ---- */

void display_init(void) {
    ESP_LOGI(TAG, "初始化 OLED SSD1306 (GPIO bit-bang, SDA=%d, SCL=%d)...", SDA, SCL);

    // GPIO 开漏 + 上拉 (模拟 Arduino 的默认状态)
    gpio_config_t io_cfg = {
        .pin_bit_mask = BIT64(SDA) | BIT64(SCL),
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_cfg);
    sda_h(); scl_h();

    // 1) 强制复位 I2C 总线
    ESP_LOGI(TAG, "复位 I2C 总线...");
    bus_reset();
    vTaskDelay(pdMS_TO_TICKS(10));

    // 2) 探测设备
    bool ack = probe();
    if (ack) ESP_LOGI(TAG, "探测: ACK @ 0x%02X", ADDR);
    else     ESP_LOGW(TAG, "探测: NACK @ 0x%02X", ADDR);
    if (!ack) {
        bus_reset(); vTaskDelay(pdMS_TO_TICKS(10));
        ack = probe();
        if (ack) ESP_LOGI(TAG, "重试后 ACK");
        else     ESP_LOGW(TAG, "重试仍 NACK");
    }
    if (!ack) {
        ESP_LOGE(TAG, "I2C 未检测到 SSD1306 @ 0x%02X!", ADDR);
        ESP_LOGE(TAG, "请检查: SDA→GPIO%d, SCL→GPIO%d, VCC→3.3V, GND→GND", SDA, SCL);
        return;
    }

    // 3) 初始化 + 全白测试
    bool init_ok = oled_init_seq();
    if (!init_ok) {
        ESP_LOGE(TAG, "SSD1306 初始化序列失败");
        return;
    }

    vTaskDelay(pdMS_TO_TICKS(500));
    s_display_ready = true;
    ESP_LOGI(TAG, "OLED SSD1306 就绪");
}

/* ---- 菜单状态 ---- */
static menu_page_t s_page = PAGE_MAIN;
static joy_dir_t   s_last_joy = JOY_NONE;
static int64_t     s_last_joy_time = 0;
static bool        s_joy_held = false;
static bool        s_joy_done = false;
static int         s_joy_debug_cnt = 0;
static int64_t     s_last_debug_print = 0;

/* ---- 摇杆解码 (返回方向, 调试模式也打印到串口) ---- */
static joy_dir_t read_joystick(const sensor_data_t* d) {
    // 每 3 秒打印一次摇杆原始值用于调试
    int64_t now = esp_timer_get_time() / 1000;
    if (now - s_last_debug_print >= 3000) {
        s_last_debug_print = now;
        ESP_LOGI(TAG, "摇杆[#%d] X=%u Y=%u SW=%d", ++s_joy_debug_cnt,
                 d->joy_x, d->joy_y, d->joy_sw);
    }

    // 按键按下 (SW 为低电平有效, 上拉输入)
    if (d->joy_sw) return JOY_PRESS;

    // ADC 摇杆方向 (参考 config.h 的 JOY_CENTER / JOY_DEADZONE)
    int dx = (int)d->joy_x - JOY_CENTER;
    int dy = (int)d->joy_y - JOY_CENTER;

    if (abs(dx) > abs(dy)) {
        if (dx < -JOY_DEADZONE) return JOY_LEFT;
        if (dx >  JOY_DEADZONE) return JOY_RIGHT;
    } else {
        if (dy < -JOY_DEADZONE) return JOY_UP;
        if (dy >  JOY_DEADZONE) return JOY_DOWN;
    }
    return JOY_NONE;
}

/* ---- 菜单导航 ---- */
static void navigate(joy_dir_t dir) {
    switch (dir) {
        case JOY_UP: case JOY_RIGHT: {
            int n = s_page + 1;
            if (n >= PAGE_COUNT) n = 0;
            s_page = (menu_page_t)n;
            break;
        }
        case JOY_DOWN: case JOY_LEFT: {
            int n = s_page - 1;
            if (n < 0) n = PAGE_COUNT - 1;
            s_page = (menu_page_t)n;
            break;
        }
        case JOY_PRESS:
            s_page = PAGE_MAIN;
            break;
        default: break;
    }
}

/* ---- 页面标题 ---- */
static const char* page_title(menu_page_t p) {
    switch (p) {
        case PAGE_MAIN:             return "== Main Dashboard ==";
        case PAGE_DETAIL_DHT:       return "-- DHT11 Temp/Humi --";
        case PAGE_DETAIL_DS18B20:   return "-- DS18B20 BodyTemp --";
        case PAGE_DETAIL_ULTRASONIC:return "-- HC-SR04 Distance --";
        case PAGE_DETAIL_MQ135:     return "-- MQ135 Air Quality --";
        case PAGE_DETAIL_LIGHT:     return "-- Light/Door Sensor --";
        default: return "";
    }
}

/* ---- 各页面渲染 ---- */
static void draw_header(menu_page_t p) {
    char buf[16];
    pstr(0, 0, page_title(p));
    snprintf(buf, sizeof(buf), "%d/%d", p + 1, PAGE_COUNT);
    pstr(106, 0, buf);
    rect(0, 9, SW, 1, true);
}

static void render_main(const sensor_data_t* d) {
    draw_header(PAGE_MAIN);
    char buf[32];
    int y = 18;  // 黄蓝分界线在 y≈16, 从 18 开始保证纯蓝色

    if (d->dht_ok)
        snprintf(buf, sizeof(buf), "DHT: %.1fC %.1f%%", d->dht_temp, d->dht_humi);
    else
        snprintf(buf, sizeof(buf), "DHT: -- err");
    pstr(0, y, buf); y += 9;

    if (d->ds_ok)
        snprintf(buf, sizeof(buf), "Body: %.1fC", d->ds_temp);
    else
        snprintf(buf, sizeof(buf), "Body: --");
    pstr(0, y, buf); y += 9;

    if (d->ultra_ok)
        snprintf(buf, sizeof(buf), "Dist: %.1f cm", d->dist_cm);
    else
        snprintf(buf, sizeof(buf), "Dist: --");
    pstr(0, y, buf); y += 9;

    snprintf(buf, sizeof(buf), "MQ135: %u", d->mq135_raw);
    pstr(0, y, buf);
    pstr(64, y, d->light_raw < alarm_thresholds_get()->light_raw ? "Door:OPEN" : "Door:OK");
    y += 9;

    // Web IP 地址 (最后一行)
    const char* ip = web_server_get_ip();
    if (ip) snprintf(buf, sizeof(buf), "Web: %s", ip);
    else    snprintf(buf, sizeof(buf), "Web: offline");
    pstr(0, 56, buf);
}

static void render_dht(const sensor_data_t* d) {
    draw_header(PAGE_DETAIL_DHT);
    char buf[24]; int y = 22;
    if (d->dht_ok) {
        snprintf(buf, sizeof(buf), "Temp: %.1f C", d->dht_temp); pstr(5, y, buf); y += 18;
        snprintf(buf, sizeof(buf), "Humi: %.1f %%", d->dht_humi); pstr(5, y, buf);
    } else {
        pstr(5, y, "Read Error!");
    }
    pstr(5, 56, "Press to return");
}

static void render_ds(const sensor_data_t* d) {
    draw_header(PAGE_DETAIL_DS18B20);
    char buf[24];
    if (d->ds_ok) {
        snprintf(buf, sizeof(buf), "%.2f C", d->ds_temp); pstr(20, 28, buf);
        pstr(20, 46, d->ds_temp > alarm_thresholds_get()->body_c ? "OVERHEAT!" : "Normal");
    } else {
        pstr(10, 28, "Read Error!");
    }
    pstr(5, 56, "Press to return");
}

static void render_ultra(const sensor_data_t* d) {
    draw_header(PAGE_DETAIL_ULTRASONIC);
    char buf[24];
    if (d->ultra_ok) {
        snprintf(buf, sizeof(buf), "%.1f cm", d->dist_cm); pstr(20, 28, buf);
        pstr(20, 46, d->dist_cm < alarm_thresholds_get()->dist_cm ? "DANGER!" : "Safe");
    } else {
        pstr(10, 28, "No echo");
    }
    pstr(5, 56, "Press to return");
}

static void render_mq135(const sensor_data_t* d) {
    draw_header(PAGE_DETAIL_MQ135);
    char buf[24];
    snprintf(buf, sizeof(buf), "Raw ADC: %u", d->mq135_raw); pstr(5, 22, buf);
    snprintf(buf, sizeof(buf), "Voltage: %.3fV", d->mq135_raw * 3.3f / 4095.0f); pstr(5, 40, buf);
    pstr(5, 56, d->mq135_raw > alarm_thresholds_get()->mq135_raw ? "Air: BAD!" : "Air: OK");
}

static void render_light(const sensor_data_t* d) {
    draw_header(PAGE_DETAIL_LIGHT);
    char buf[24];
    snprintf(buf, sizeof(buf), "Light ADC: %u", d->light_raw); pstr(5, 24, buf);
    pstr(5, 42, d->light_raw < alarm_thresholds_get()->light_raw ? "Door: OPEN" : "Door: CLOSED");
    pstr(5, 56, "Press to return");
}

/* ---- 公共接口 ---- */

void display_update(const sensor_data_t* d) {
    if (!s_display_ready) return;

    // 摇杆处理 (带长按重复)
    int64_t now = esp_timer_get_time() / 1000;
    joy_dir_t j = read_joystick(d);

    if (j != JOY_NONE) {
        if (j != s_last_joy) {
            // 新方向
            navigate(j);
            s_last_joy = j;
            s_last_joy_time = now;
            s_joy_held = false;
            s_joy_done = true;
        } else if (!s_joy_done && (now - s_last_joy_time >= JOY_HOLD_MS)) {
            // 长按重复
            navigate(j);
            s_last_joy_time = now;
            s_joy_held = true;
        }
    } else {
        s_last_joy = JOY_NONE;
        s_joy_held = false;
        s_joy_done = false;
    }

    // 渲染当前页面
    cls();
    switch (s_page) {
        case PAGE_MAIN:             render_main(d);   break;
        case PAGE_DETAIL_DHT:       render_dht(d);    break;
        case PAGE_DETAIL_DS18B20:   render_ds(d);     break;
        case PAGE_DETAIL_ULTRASONIC:render_ultra(d);  break;
        case PAGE_DETAIL_MQ135:     render_mq135(d);  break;
        case PAGE_DETAIL_LIGHT:     render_light(d);  break;
        default: break;
    }
    flush();
}

menu_page_t display_get_page(void) { return s_page; }

void display_show_ip(const char* ip) {
    if (!s_display_ready || !ip) return;
    cls();
    pstr(0, 8, "WiFi Connected!");
    pstr(0, 24, "Web Dashboard:");
    pstr(0, 40, ip);
    pstr(0, 56, "Press to return");
    flush();
    vTaskDelay(pdMS_TO_TICKS(3000));
}
