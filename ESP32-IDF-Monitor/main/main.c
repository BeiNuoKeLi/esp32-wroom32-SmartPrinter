#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "config.h"
#include "sensors.h"
#include "display.h"
#include "alarm.h"

static const char* TAG = "MAIN";

void app_main(void) {
    // NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES) { nvs_flash_erase(); nvs_flash_init(); }

    ESP_LOGI(TAG, "=== ESP32 3D打印监测终端 IDF v1.0 ===");

    // 初始化所有外设
    sensors_init();
    display_init();
    alarm_init();

    ESP_LOGI(TAG, "系统就绪, 进入主循环");

    sensor_data_t data;
    int64_t last_sample = 0, last_display = 0, last_print = 0;
    int loop = 0;

    while (1) {
        int64_t now = esp_timer_get_time() / 1000;

        // 传感器采集
        if (now - last_sample >= SAMPLE_MS) {
            last_sample = now;
            sensors_read(&data);
            alarm_level_t al = alarm_check(&data);

            // 串口输出
            if (now - last_print >= 2000) {
                last_print = now;
                ESP_LOGI(TAG, "#%d DHT:%s DS:%s Dist:%s MQ135:%u Light:%u",
                    ++loop,
                    data.dht_ok ? "OK" : "FAIL",
                    data.ds_ok ? "OK" : "FAIL",
                    data.ultra_ok ? "OK" : "FAIL",
                    data.mq135_raw, data.light_raw);
            }

            // 报警
            if (al == ALARM_CRIT) {
                gpio_set_level(BUZZER_GPIO, (loop & 1));
                gpio_set_level(LED_GPIO, (loop & 1));
            } else if (al == ALARM_WARN) {
                gpio_set_level(LED_GPIO, (loop & 4) == 0);
            }
        }

        // OLED 刷新
        if (now - last_display >= DISPLAY_MS) {
            last_display = now;
            display_update(&data);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
