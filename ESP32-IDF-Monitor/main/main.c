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
#include "web_server.h"

static const char* TAG = "MAIN";

void app_main(void) {
    // NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES) { nvs_flash_erase(); nvs_flash_init(); }

    ESP_LOGI(TAG, "=== ESP32 3D打印监测终端 IDF v2.0 (Web) ===");

    // 初始化所有外设
    sensors_init();
    display_init();
    alarm_init();

    // 从 NVS 加载上次保存的报警阈值 (失败则使用 config.h 默认值)
    alarm_thresholds_load();

    // 启动 WiFi + mDNS + HTTP Server (阻塞直到 WiFi 就绪或失败)
    web_server_start();

    // OLED 显示 IP 地址 3 秒 (方便用户用浏览器直接访问)
    const char* ip = web_server_get_ip();
    if (ip) display_show_ip(ip);

    ESP_LOGI(TAG, "系统就绪, 进入主循环");

    sensor_data_t data = {0};
    int64_t last_sample = 0, last_display = 0, last_print = 0;
    int loop = 0;

    while (1) {
        int64_t now = esp_timer_get_time() / 1000;

        // 传感器采集
        if (now - last_sample >= SAMPLE_MS) {
            last_sample = now;
            sensors_read(&data);
            char alarm_reason[64];
            alarm_level_t al = alarm_check_detail(&data, alarm_reason, sizeof(alarm_reason));

            // 发布传感器数据+报警级别+原因到 Web Server (线程安全)
            web_server_publish_sensors(&data, al, alarm_reason);

            ++loop;  // 每 500ms 递增, 用于报警计时

            // 串口输出
            if (now - last_print >= 2000) {
                last_print = now;
                ESP_LOGI(TAG, "#%d DHT:%s Dist:%s MQ135:%u Light:%u",
                    loop,
                    data.dht_ok ? "OK" : "FAIL",
                    data.ultra_ok ? "OK" : "FAIL",
                    data.mq135_raw, data.light_raw);
            }

            // 报警执行
            if (al == ALARM_CRIT) {
                gpio_set_level(BUZZER_GPIO, 1);
                gpio_set_level(LED_GPIO, 1);
            } else if (al == ALARM_WARN) {
                // 急促闪烁: 100ms ON → 持续 OFF 直到下次采样
                gpio_set_level(BUZZER_GPIO, 1);
                gpio_set_level(LED_GPIO, 1);
                vTaskDelay(pdMS_TO_TICKS(100));
                gpio_set_level(BUZZER_GPIO, 0);
                gpio_set_level(LED_GPIO, 0);
            } else {
                gpio_set_level(BUZZER_GPIO, 0);
                gpio_set_level(LED_GPIO, 0);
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
