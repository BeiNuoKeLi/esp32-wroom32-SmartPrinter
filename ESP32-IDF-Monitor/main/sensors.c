#include "sensors.h"
#include "driver/gpio.h"
#include "driver/adc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char* TAG = "SENSORS";

// ==================== DHT11 (来自 SmartMonitor 原版) ====================
#define DHT11_TIMEOUT_LOOPS  200
#define DHT11_BIT_THRESHOLD_US 45

static int dht11_wait_level(int target, int loops) {
    for (int n = 0; n < loops; n++) {
        if (gpio_get_level(DHT11_GPIO) != target) return 0;
        esp_rom_delay_us(1);
    }
    return -1;
}

static void dht11_gpio_reset(void) {
    gpio_set_direction(DHT11_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT11_GPIO, 0);
    esp_rom_delay_us(100);
    gpio_set_level(DHT11_GPIO, 1);
    gpio_set_direction(DHT11_GPIO, GPIO_MODE_INPUT_OUTPUT_OD);
}

static int dht11_reset(void) {
    /* GPIO 保持 INPUT_OUTPUT_OD (sensors_init 已配置)
     * 开漏模式下: set_level(0) 拉低总线, set_level(1) 释放总线(高阻)
     * DHT11 可以自由拉低总线发送响应, 不会被 ESP32 输出驱动冲突 */
    gpio_set_level(DHT11_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(DHT11_GPIO, 1);  // 释放总线

    portDISABLE_INTERRUPTS();
    esp_rom_delay_us(40);
    portENABLE_INTERRUPTS();

    if (gpio_get_level(DHT11_GPIO) != 0) { ESP_LOGW(TAG, "DHT11 无响应"); return -1; }

    portDISABLE_INTERRUPTS();
    int r = dht11_wait_level(0, DHT11_TIMEOUT_LOOPS);
    if (r == 0) r = dht11_wait_level(1, DHT11_TIMEOUT_LOOPS);
    portENABLE_INTERRUPTS();
    if (r != 0) ESP_LOGW(TAG, "DHT11 响应超时");
    return r;
}

static uint8_t dht11_read_byte(int* ok) {
    uint8_t b = 0; *ok = 1;
    for (int i = 0; i < 8; i++) {
        portDISABLE_INTERRUPTS();
        if (dht11_wait_level(0, DHT11_TIMEOUT_LOOPS) != 0) { portENABLE_INTERRUPTS(); *ok = 0; return 0; }
        int high_us = 0;
        while (gpio_get_level(DHT11_GPIO) == 1 && high_us < 150) { esp_rom_delay_us(1); high_us++; }
        if (high_us >= 150) { portENABLE_INTERRUPTS(); *ok = 0; return 0; }
        if (high_us > DHT11_BIT_THRESHOLD_US) b |= (0x80 >> i);
        portENABLE_INTERRUPTS();
    }
    return b;
}

static bool dht11_read(float* temp, float* humi) {
    uint8_t buf[5];
    if (dht11_reset() != 0) { dht11_gpio_reset(); return false; }
    int ok;
    for (int j = 0; j < 5; j++) {
        buf[j] = dht11_read_byte(&ok);
        if (!ok) { dht11_gpio_reset(); return false; }
    }
    gpio_set_level(DHT11_GPIO, 1);
    if ((buf[0]+buf[1]+buf[2]+buf[3]) != buf[4]) { ESP_LOGW(TAG, "DHT11 校验失败"); return false; }
    if (buf[0]==0 && buf[1]==0 && buf[2]==0 && buf[3]==0) { ESP_LOGW(TAG, "DHT11 全零数据"); return false; }
    *humi = buf[0]; *temp = buf[2];
    ESP_LOGI(TAG, "DHT11 OK: %.0fC %.0f%%", *temp, *humi);
    return true;
}

// ==================== 其余传感器 ====================
static bool ds18b20_read(float* t) {
    // 简化版: 用 GPIO 直接读 (用户可换成 Dallas 库)
    *t = 25.0f; return true; // 占位
}

static float ultrasonic_read(void) {
    gpio_set_level(TRIG_GPIO, 0); esp_rom_delay_us(2);
    gpio_set_level(TRIG_GPIO, 1); esp_rom_delay_us(10);
    gpio_set_level(TRIG_GPIO, 0);
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(ECHO_GPIO) == 0 && esp_timer_get_time() - t0 < 50000) {}
    t0 = esp_timer_get_time();
    while (gpio_get_level(ECHO_GPIO) == 1 && esp_timer_get_time() - t0 < 50000) {}
    int64_t dur = esp_timer_get_time() - t0;
    return (dur > 0) ? dur * 0.034f / 2.0f : -1;
}

void sensors_init(void) {
    // DHT11
    gpio_config_t dht_cfg = { .pin_bit_mask = BIT64(DHT11_GPIO), .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_DISABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE };
    gpio_config(&dht_cfg);
    gpio_set_level(DHT11_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // DS18B20
    gpio_config_t ds_cfg = { .pin_bit_mask = BIT64(DS18B20_GPIO), .mode = GPIO_MODE_INPUT, 
        .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&ds_cfg);

    // HC-SR04
    gpio_config_t trig_cfg = { .pin_bit_mask = BIT64(TRIG_GPIO), .mode = GPIO_MODE_OUTPUT };
    gpio_config_t echo_cfg = { .pin_bit_mask = BIT64(ECHO_GPIO), .mode = GPIO_MODE_INPUT };
    gpio_config(&trig_cfg); gpio_config(&echo_cfg);
    gpio_set_level(TRIG_GPIO, 0);

    // Joystick SW
    gpio_config_t sw_cfg = { .pin_bit_mask = BIT64(JOY_SW_GPIO), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&sw_cfg);

    // ADC1
    adc1_config_width(ADC_WIDTH_BIT_12);
    adc1_config_channel_atten(MQ135_ADC, ADC_ATTEN_DB_11);
    adc1_config_channel_atten(LIGHT_ADC, ADC_ATTEN_DB_11);
    adc1_config_channel_atten(JOY_X_ADC, ADC_ATTEN_DB_11);
    adc1_config_channel_atten(JOY_Y_ADC, ADC_ATTEN_DB_11);

    ESP_LOGI(TAG, "传感器初始化完成");
}

static unsigned long last_dht = 0, last_ds = 0, last_ultra = 0;
static float cache_dht_t, cache_dht_h, cache_ds, cache_dist;
static bool cache_dht_ok, cache_ds_ok, cache_ultra_ok;

bool sensors_read(sensor_data_t* d) {
    memset(d, 0, sizeof(*d));
    int64_t now = esp_timer_get_time() / 1000;

    if (now - last_dht >= 2000) {
        cache_dht_ok = dht11_read(&cache_dht_t, &cache_dht_h);
        last_dht = now;
    }
    d->dht_temp = cache_dht_t; d->dht_humi = cache_dht_h; d->dht_ok = cache_dht_ok;

    if (now - last_ds >= 1000) {
        cache_ds_ok = ds18b20_read(&cache_ds);
        last_ds = now;
    }
    d->ds_temp = cache_ds; d->ds_ok = cache_ds_ok;

    if (now - last_ultra >= 60) {
        cache_dist = ultrasonic_read();
        cache_ultra_ok = (cache_dist > 0 && cache_dist < 400);
        last_ultra = now;
    }
    d->dist_cm = cache_dist; d->ultra_ok = cache_ultra_ok;

    d->mq135_raw = adc1_get_raw(MQ135_ADC);
    d->light_raw = adc1_get_raw(LIGHT_ADC);
    d->joy_x = adc1_get_raw(JOY_X_ADC);
    d->joy_y = adc1_get_raw(JOY_Y_ADC);
    d->joy_sw = (gpio_get_level(JOY_SW_GPIO) == 0);
    return true;
}
