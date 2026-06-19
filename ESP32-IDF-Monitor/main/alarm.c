#include "alarm.h"
#include "config.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>

static const char* TAG = "ALARM";

// 全局运行时阈值, 初始化为 config.h 默认值
static alarm_thresholds_t g_thresholds = {
    .dist_cm    = ALARM_DEFAULT_DIST_CM,
    .mq135_raw  = ALARM_DEFAULT_MQ135_RAW,
    .humi_pct   = ALARM_DEFAULT_HUMI_PCT,
    .temp_c     = ALARM_DEFAULT_TEMP_C,
    .body_c     = ALARM_DEFAULT_BODY_C,
    .light_raw  = ALARM_DEFAULT_LIGHT_RAW,
};

void alarm_init(void) {
    gpio_set_direction(BUZZER_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(BUZZER_GPIO, 0);
    gpio_set_level(LED_GPIO, 0);
}

void alarm_thresholds_load(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open("alarm", NVS_READONLY, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS 无阈值记录, 使用默认值");
        return;
    }

    // 整体以 blob 读取, 缓存足够存放整个结构体
    alarm_thresholds_t buf;
    size_t required_size = sizeof(buf);
    err = nvs_get_blob(handle, "thresholds", &buf, &required_size);
    if (err == ESP_OK && required_size == sizeof(alarm_thresholds_t)) {
        memcpy(&g_thresholds, &buf, sizeof(alarm_thresholds_t));
        ESP_LOGI(TAG, "阈值已从 NVS 加载: dist=%.1f mq135=%u humi=%.1f temp=%.1f body=%.1f light=%u",
                 g_thresholds.dist_cm, g_thresholds.mq135_raw, g_thresholds.humi_pct,
                 g_thresholds.temp_c, g_thresholds.body_c, g_thresholds.light_raw);
    } else {
        ESP_LOGW(TAG, "NVS blob 读取失败或大小不匹配, 保持默认值");
    }

    nvs_close(handle);
}

void alarm_thresholds_save(const alarm_thresholds_t* t) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open("alarm", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 打开失败");
        return;
    }

    err = nvs_set_blob(handle, "thresholds", t, sizeof(alarm_thresholds_t));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS blob 写入失败: %s", esp_err_to_name(err));
    } else {
        nvs_commit(handle);
    }
    nvs_close(handle);

    // 同时更新运行时全局阈值
    memcpy(&g_thresholds, t, sizeof(alarm_thresholds_t));

    ESP_LOGI(TAG, "阈值已保存到 NVS");
}

const alarm_thresholds_t* alarm_thresholds_get(void) {
    return &g_thresholds;
}

alarm_level_t alarm_check(const sensor_data_t* d) {
    if (d->ultra_ok && d->dist_cm < g_thresholds.dist_cm) return ALARM_CRIT;
    if (d->mq135_raw >= g_thresholds.mq135_raw) return ALARM_CRIT;
    if (d->dht_ok) {
        if (d->dht_humi >= g_thresholds.humi_pct) return ALARM_WARN;
        if (d->dht_temp >= g_thresholds.temp_c)  return ALARM_WARN;
    }
    if (d->ds_ok && d->ds_temp >= g_thresholds.body_c) return ALARM_WARN;
    if (d->light_raw < g_thresholds.light_raw) return ALARM_WARN;  // 光敏反向: ADC越低=越亮=门开
    return ALARM_OFF;
}

alarm_level_t alarm_check_detail(const sensor_data_t* d, char* reason, int reason_len) {
    reason[0] = '\0';
    alarm_level_t level = ALARM_OFF;
    bool first = true;

    // 逐项检查所有报警条件, 收集全部触发原因
    if (d->ultra_ok && d->dist_cm < g_thresholds.dist_cm) {
        level = ALARM_CRIT;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "距离过近");
    }
    if (d->mq135_raw >= g_thresholds.mq135_raw) {
        if (level < ALARM_CRIT) level = ALARM_CRIT;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "空气超标");
    }
    if (d->dht_ok && d->dht_temp >= g_thresholds.temp_c) {
        if (level < ALARM_WARN) level = ALARM_WARN;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "温度偏高");
    }
    if (d->dht_ok && d->dht_humi >= g_thresholds.humi_pct) {
        if (level < ALARM_WARN) level = ALARM_WARN;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "湿度过高");
    }
    if (d->ds_ok && d->ds_temp >= g_thresholds.body_c) {
        if (level < ALARM_WARN) level = ALARM_WARN;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "体温偏高");
    }
    if (d->light_raw < g_thresholds.light_raw) {
        if (level < ALARM_WARN) level = ALARM_WARN;
        if (!first) strcat(reason, ",");
        first = false;
        strcat(reason, "门已打开");
    }

    return level;
}
