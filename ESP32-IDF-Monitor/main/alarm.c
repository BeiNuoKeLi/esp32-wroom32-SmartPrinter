#include "alarm.h"
#include "config.h"
#include "driver/gpio.h"

void alarm_init(void) {
    gpio_set_direction(BUZZER_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(BUZZER_GPIO, 0);
    gpio_set_level(LED_GPIO, 0);
}

alarm_level_t alarm_check(const sensor_data_t* d) {
    if (d->ultra_ok && d->dist_cm < ALARM_DIST_CM) return ALARM_CRIT;
    if (d->mq135_raw >= ALARM_MQ135_RAW) return ALARM_CRIT;
    if (d->dht_ok) {
        if (d->dht_humi >= ALARM_HUMI_PCT) return ALARM_WARN;
        if (d->dht_temp >= ALARM_TEMP_C)  return ALARM_WARN;
    }
    if (d->ds_ok && d->ds_temp >= ALARM_BODY_C) return ALARM_WARN;
    if (d->light_raw > ALARM_LIGHT_RAW) return ALARM_WARN;
    return ALARM_OFF;
}
