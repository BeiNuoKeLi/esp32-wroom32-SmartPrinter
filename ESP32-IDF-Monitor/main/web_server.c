#include "web_server.h"
#include "config.h"
#include "alarm.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "mdns.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/err.h"
#include "lwip/sys.h"
#include <string.h>
#include <stdio.h>

static const char* TAG = "WEB";

// ==================== 全局传感器数据 + 互斥锁 ====================
static sensor_data_t g_web_sensors;
static volatile int g_alarm_level = 0;   // 0=OFF, 1=WARN, 2=CRIT
static char g_alarm_reason[64] = "";     // 报警原因 (ESP32 直接计算, 不依赖 JS)
static portMUX_TYPE g_sensor_mux = portMUX_INITIALIZER_UNLOCKED;

// ==================== WiFi 事件组 ====================
static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1
static int s_retry_num = 0;
static char s_ip_str[16] = {0};  // "xxx.xxx.xxx.xxx"

static void wifi_event_handler(void* arg, esp_event_base_t event_base,
                               int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGI(TAG, "WiFi 重连 %d/%d", s_retry_num, WIFI_MAX_RETRY);
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* evt = (ip_event_got_ip_t*)event_data;
        s_retry_num = 0;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&evt->ip_info.ip));
        ESP_LOGI(TAG, "IP: %s", s_ip_str);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta(void) {
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t any_id_inst;
    esp_event_handler_instance_t got_ip_inst;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                        &wifi_event_handler, NULL, &any_id_inst));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                        &wifi_event_handler, NULL, &got_ip_inst));

    wifi_config_t wifi_config = {};
    strcpy((char*)wifi_config.sta.ssid, WIFI_SSID);
    strcpy((char*)wifi_config.sta.password, WIFI_PASS);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "WiFi STA 启动, SSID: %s", WIFI_SSID);

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
            pdFALSE, pdFALSE, portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "WiFi 已连接");
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGE(TAG, "WiFi 连接失败, 继续运行(无 Web)");
        return;
    }
}

// ==================== mDNS ====================
static void mdns_init_service(void) {
    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set(MDNS_NAME));
    ESP_ERROR_CHECK(mdns_instance_name_set("ESP32 3D Print Monitor"));
    ESP_ERROR_CHECK(mdns_service_add(NULL, "_http", "_tcp", WEB_SERVER_PORT, NULL, 0));
    ESP_LOGI(TAG, "mDNS 已注册: http://%s.local", MDNS_NAME);
}

// ==================== JSON 简易编解码 ====================
// 从 JSON 字符串中提取指定 key 的 float 值, 返回 0 表示未找到
static float json_get_float(const char* json, const char* key) {
    char search[64];
    snprintf(search, sizeof(search), "\"%s\"", key);
    const char* p = strstr(json, search);
    if (!p) return -9999.0f;
    p = strchr(p, ':');
    if (!p) return -9999.0f;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') p++;  // 兼容字符串格式值
    return strtof(p, NULL);
}

static int json_get_int(const char* json, const char* key) {
    char search[64];
    snprintf(search, sizeof(search), "\"%s\"", key);
    const char* p = strstr(json, search);
    if (!p) return -9999;
    p = strchr(p, ':');
    if (!p) return -9999;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') p++;  // 兼容字符串格式值
    return atoi(p);
}

// ==================== 嵌入式仪表盘 HTML (前向声明) ====================
static const char DASHBOARD_HTML[];

// ==================== HTTP 路由处理 ====================

// GET / — 返回仪表盘 HTML 页面
static esp_err_t root_get_handler(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, DASHBOARD_HTML);
    return ESP_OK;
}

// GET /api/sensors — 返回当前传感器数据 JSON
static esp_err_t sensors_get_handler(httpd_req_t* req) {
    sensor_data_t d;
    portENTER_CRITICAL(&g_sensor_mux);
    memcpy(&d, &g_web_sensors, sizeof(sensor_data_t));
    portEXIT_CRITICAL(&g_sensor_mux);

    int al = g_alarm_level;
    const char* reason = g_alarm_reason;
    char json[512];
    snprintf(json, sizeof(json),
        "{"
        "\"dht_temp\":%.1f,\"dht_humi\":%.1f,\"dht_ok\":%s,"
        "\"dist_cm\":%.1f,\"ultra_ok\":%s,"
        "\"mq135_raw\":%u,\"light_raw\":%u,"
        "\"alarm\":%d,\"alarm_reason\":\"%s\""
        "}",
        d.dht_temp, d.dht_humi, d.dht_ok ? "true" : "false",
        d.dist_cm, d.ultra_ok ? "true" : "false",
        d.mq135_raw, d.light_raw,
        al, reason);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

// GET /api/thresholds — 返回当前阈值 JSON
static esp_err_t thresholds_get_handler(httpd_req_t* req) {
    const alarm_thresholds_t* t = alarm_thresholds_get();
    char json[224];
    snprintf(json, sizeof(json),
        "{"
        "\"dist_cm\":%.1f,\"mq135_raw\":%u,"
        "\"humi_pct\":%.1f,\"temp_c\":%.1f,"
        "\"light_raw\":%u"
        "}",
        t->dist_cm, t->mq135_raw,
        t->humi_pct, t->temp_c,
        t->light_raw);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

// POST /api/thresholds — 更新阈值
static esp_err_t thresholds_post_handler(httpd_req_t* req) {
    char buf[256] = {0};
    int recv = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }
    buf[recv] = '\0';
    ESP_LOGI(TAG, "POST /api/thresholds: %s", buf);

    alarm_thresholds_t t = *alarm_thresholds_get();  // 从当前值开始

    float fv;
    int iv;

    fv = json_get_float(buf, "dist_cm");    if (fv != -9999.0f && fv > 0) t.dist_cm = fv;
    iv = json_get_int(buf, "mq135_raw");    if (iv != -9999)     t.mq135_raw = (uint16_t)iv;
    fv = json_get_float(buf, "humi_pct");   if (fv != -9999.0f)  t.humi_pct = fv;
    fv = json_get_float(buf, "temp_c");     if (fv != -9999.0f)  t.temp_c = fv;
    iv = json_get_int(buf, "light_raw");    if (iv != -9999)     t.light_raw = (uint16_t)iv;

    alarm_thresholds_save(&t);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    return ESP_OK;
}

// ==================== HTTP Server 注册 ====================
static httpd_handle_t start_httpd(void) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = WEB_SERVER_PORT;
    config.lru_purge_enable = true;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP Server 启动失败");
        return NULL;
    }

    httpd_uri_t uri_root = {
        .uri = "/", .method = HTTP_GET,
        .handler = root_get_handler, .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_root);

    httpd_uri_t uri_sensors = {
        .uri = "/api/sensors", .method = HTTP_GET,
        .handler = sensors_get_handler, .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_sensors);

    httpd_uri_t uri_thr_get = {
        .uri = "/api/thresholds", .method = HTTP_GET,
        .handler = thresholds_get_handler, .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_thr_get);

    httpd_uri_t uri_thr_post = {
        .uri = "/api/thresholds", .method = HTTP_POST,
        .handler = thresholds_post_handler, .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_thr_post);

    ESP_LOGI(TAG, "HTTP Server 已启动 :%d", WEB_SERVER_PORT);
    return server;
}

// ==================== 公开 API ====================
void web_server_start(void) {
    wifi_init_sta();
    mdns_init_service();
    start_httpd();
    ESP_LOGI(TAG, "Web 服务就绪 → http://%s.local", MDNS_NAME);
}

void web_server_publish_sensors(const sensor_data_t* d, alarm_level_t al, const char* alarm_reason) {
    portENTER_CRITICAL(&g_sensor_mux);
    memcpy(&g_web_sensors, d, sizeof(sensor_data_t));
    g_alarm_level = (int)al;
    strncpy(g_alarm_reason, alarm_reason ? alarm_reason : "", sizeof(g_alarm_reason) - 1);
    g_alarm_reason[sizeof(g_alarm_reason) - 1] = '\0';
    portEXIT_CRITICAL(&g_sensor_mux);
}

const char* web_server_get_ip(void) {
    return s_ip_str[0] ? s_ip_str : NULL;
}

// ==================== 嵌入式仪表盘 HTML ====================
static const char DASHBOARD_HTML[] =
"<!DOCTYPE html>"
"<html lang=\"zh-CN\">"
"<head>"
"<meta charset=\"UTF-8\">"
"<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">"
"<title>ESP32 3D打印监测</title>"
"<style>"
"*{margin:0;padding:0;box-sizing:border-box}"
"body{font-family:'Segoe UI',system-ui,sans-serif;background:#0a0a14;color:#e0e0e0;min-height:100vh;padding:16px}"
".header{text-align:center;padding:20px 0;margin-bottom:20px}"
".header h1{font-size:1.6rem;font-weight:700;background:linear-gradient(135deg,#4fc3f7,#81c784);-webkit-background-clip:text;-webkit-text-fill-color:transparent;background-clip:text}"
".header .sub{font-size:0.8rem;color:#666;margin-top:4px}"
".alarm-card{display:flex;align-items:center;justify-content:center;gap:16px;padding:20px 24px;border-radius:16px;margin-bottom:24px;border:2px solid;transition:all 0.5s;font-size:1.6rem;font-weight:800;letter-spacing:2px;text-align:center}"
".alarm-card.off{background:linear-gradient(135deg,rgba(76,175,80,0.12),rgba(129,199,132,0.08));border-color:rgba(76,175,80,0.3);color:#81c784}"
".alarm-card.warn{background:linear-gradient(135deg,rgba(255,152,0,0.15),rgba(255,183,77,0.1));border-color:rgba(255,152,0,0.5);color:#ffb74d;animation:alarm-pulse 0.5s infinite}"
".alarm-card.crit{background:linear-gradient(135deg,rgba(244,67,54,0.18),rgba(239,154,154,0.08));border-color:rgba(244,67,54,0.6);color:#f44336;animation:alarm-pulse 0.5s infinite;text-shadow:0 0 30px rgba(244,67,54,0.4)}"
".alarm-icon{font-size:2.2rem;line-height:1}"
".alarm-hint{font-size:0.8rem;font-weight:400;letter-spacing:0;opacity:0.75}"
"@keyframes alarm-pulse{0%,100%{transform:scale(1)}50%{transform:scale(1.02);box-shadow:0 0 24px currentColor}}"
".cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(280px,1fr));gap:16px;margin-bottom:24px}"
".card{background:#1a1a2e;border-radius:16px;padding:20px;border:1px solid #2a2a3e;transition:all 0.3s;position:relative;overflow:hidden}"
".card.crit{border-color:#f44336;animation:glitch-border 0.3s infinite}"
".card.crit::before{content:'';position:absolute;top:0;left:0;right:0;bottom:0;background:linear-gradient(135deg,rgba(244,67,54,0.05),transparent);pointer-events:none}"
"@keyframes glitch-border{0%,100%{border-color:#f44336}25%{border-color:#ffeb3b}50%{border-color:#ff5722}75%{border-color:#e91e63}}"
".card.warn{border-color:#ff9800}"
".card-title{font-size:0.85rem;color:#888;text-transform:uppercase;letter-spacing:1px;margin-bottom:8px}"
".card-value{font-size:2.2rem;font-weight:700;color:#fff;margin-bottom:4px;transition:color 0.5s}"
".card-value.crit-v{color:#f44336;text-shadow:0 0 20px rgba(244,67,54,0.5)}"
".card-value.warn-v{color:#ff9800}"
".card-unit{font-size:0.9rem;color:#666;margin-bottom:8px}"
".card-status{font-size:0.75rem;padding:2px 10px;border-radius:20px;display:inline-block}"
".card-status.ok{background:rgba(76,175,80,0.2);color:#81c784}"
".card-status.warn-s{background:rgba(255,152,0,0.2);color:#ffb74d}"
".card-status.crit-s{background:rgba(244,67,54,0.2);color:#ef9a9a}"
".card-status.offline{background:rgba(158,158,158,0.2);color:#9e9e9e}"
".section-title{font-size:1.1rem;color:#aaa;margin-bottom:12px;padding-bottom:8px;border-bottom:1px solid #2a2a3e}"
".slider-group{margin-bottom:16px;display:flex;align-items:center;flex-wrap:wrap;gap:8px}"
".slider-group label{width:120px;font-size:0.85rem;color:#aaa}"
".slider-group input[type=range]{flex:1;min-width:120px;accent-color:#4fc3f7}"
".slider-group .val{width:60px;text-align:right;font-size:0.85rem;color:#4fc3f7;font-weight:600}"
".btn-save{background:linear-gradient(135deg,#4fc3f7,#29b6f6);color:#000;border:none;padding:10px 32px;border-radius:8px;font-size:0.95rem;font-weight:600;cursor:pointer;transition:all 0.3s;margin-top:8px}"
".btn-save:hover{transform:translateY(-2px);box-shadow:0 4px 20px rgba(79,195,247,0.4)}"
".btn-save:active{transform:translateY(0)}"
".toast{position:fixed;bottom:24px;left:50%;transform:translateX(-50%);background:#333;color:#fff;padding:10px 24px;border-radius:8px;font-size:0.85rem;opacity:0;transition:opacity 0.3s;z-index:100;pointer-events:none}"
".toast.show{opacity:1}"
".update-time{text-align:center;font-size:0.7rem;color:#444;margin-top:16px}"
"@media(max-width:600px){.card-value{font-size:1.8rem}.cards{grid-template-columns:1fr}}"
"</style>"
"</head>"
"<body>"
"<div class=\"header\">"
"<h1>ESP32 3D打印监测终端</h1>"
"<p class=\"sub\">Web Dashboard · mDNS</p>"
"</div>"
"<div class=\"alarm-card off\" id=\"alarm-card\">"
"<span class=\"alarm-icon\" id=\"alarm-icon\">✅</span>"
"<div style=\"display:flex;flex-direction:column;align-items:flex-start;gap:4px\">"
"<span id=\"alarm-text\">系统正常</span>"
"<span class=\"alarm-hint\" id=\"alarm-hint\">LED 关闭 · 蜂鸣器静音</span>"
"</div>"
"</div>"
"<div class=\"cards\">"
"<div class=\"card\" id=\"card-dht\">"
"<div class=\"card-title\">DHT11 温湿度</div>"
"<div class=\"card-value\" id=\"v-dht-temp\">--</div>"
"<div class=\"card-unit\">°C / 温度</div>"
"<div class=\"card-value\" id=\"v-dht-humi\" style=\"font-size:1.6rem\">--</div>"
"<div class=\"card-unit\">% / 湿度</div>"
"<span class=\"card-status offline\" id=\"s-dht\">离线</span>"
"</div>"
"<div class=\"card\" id=\"card-ultra\">"
"<div class=\"card-title\">HC-SR04 距离</div>"
"<div class=\"card-value\" id=\"v-ultra\">--</div>"
"<div class=\"card-unit\">cm</div>"
"<span class=\"card-status offline\" id=\"s-ultra\">离线</span>"
"</div>"
"<div class=\"card\" id=\"card-mq135\">"
"<div class=\"card-title\">MQ135 空气质量</div>"
"<div class=\"card-value\" id=\"v-mq135\">--</div>"
"<div class=\"card-unit\">ADC 原始值</div>"
"<span class=\"card-status offline\" id=\"s-mq135\">离线</span>"
"</div>"
"<div class=\"card\" id=\"card-light\">"
"<div class=\"card-title\">光敏 / 门磁</div>"
"<div class=\"card-value\" id=\"v-light\">--</div>"
"<div class=\"card-unit\">ADC 原始值</div>"
"<span class=\"card-status offline\" id=\"s-light\">离线</span>"
"</div>"
"</div>"
"<div class=\"section-title\">⚙️ 报警阈值调整</div>"
"<div id=\"sliders\"></div>"
"<button class=\"btn-save\" onclick=\"saveThresholds()\">保存阈值</button>"
"<div class=\"toast\" id=\"toast\"></div>"
"<div class=\"update-time\" id=\"update-time\"></div>"
"<script>"
"let currentThresholds={};"
"let currentData={};"
"let alarmLevel='off';"
"function showToast(msg){const t=document.getElementById('toast');t.textContent=msg;t.classList.add('show');setTimeout(()=>t.classList.remove('show'),2000)}"
"async function fetchSensors(){try{const r=await fetch('/api/sensors');currentData=await r.json();updateUI();checkAlarm()}catch(e){console.error(e)}document.getElementById('update-time').textContent='更新 '+new Date().toLocaleTimeString()}"
"async function fetchThresholds(){try{const r=await fetch('/api/thresholds');currentThresholds=await r.json();renderSliders()}catch(e){} }"
"function updateUI(){"
"const d=currentData;"
"if(!d.dht_temp)return;"
"document.getElementById('v-dht-temp').textContent=d.dht_temp.toFixed(1);"
"document.getElementById('v-dht-humi').textContent=d.dht_humi.toFixed(1);"
"document.getElementById('s-dht').textContent=d.dht_ok?'在线':'离线';"
"document.getElementById('s-dht').className='card-status '+(d.dht_ok?'ok':'offline');"
"document.getElementById('v-ultra').textContent=d.ultra_ok?d.dist_cm.toFixed(1):'--';"
"document.getElementById('s-ultra').textContent=d.ultra_ok?'在线':'离线';"
"document.getElementById('s-ultra').className='card-status '+(d.ultra_ok?'ok':'offline');"
"document.getElementById('v-mq135').textContent=d.mq135_raw;"
"document.getElementById('s-mq135').className='card-status ok';document.getElementById('s-mq135').textContent='在线';"
"document.getElementById('v-light').textContent=d.light_raw;"
"document.getElementById('s-light').className='card-status ok';document.getElementById('s-light').textContent='在线';"
"}"
"function checkAlarm(){"
"const d=currentData,t=currentThresholds;"
"let level,icon,msg,hint;"
"if(d.alarm===2){level='crit';icon='🚨';msg='严重报警';hint='LED 常亮 · 蜂鸣器长鸣'} "
"else if(d.alarm===1){level='warn';icon='⚠️';msg='警告报警';hint='LED 急促闪烁 · 蜂鸣器急促嘀嘀'} "
"else{level='off';icon='✅';msg='系统正常';hint='LED 关闭 · 蜂鸣器静音'}"
"/* 使用 ESP32 提供的 alarm_reason, 不再依赖 JS 重新计算 */"
"if(d.alarm_reason&&d.alarm_reason.length>0){msg=(level==='off'?msg:d.alarm_reason)}"
"alarmLevel=level;"
"const card=document.getElementById('alarm-card');"
"card.className='alarm-card '+level;"
"document.getElementById('alarm-icon').textContent=icon;"
"document.getElementById('alarm-text').textContent=msg;"
"document.getElementById('alarm-hint').textContent=hint;"
"['card-dht','card-ultra','card-mq135','card-light'].forEach(id=>document.getElementById(id).classList.remove('crit','warn'));"
"document.querySelectorAll('.warn-v').forEach(el=>el.classList.remove('warn-v'));"
"/* 根据原因字符串高亮对应卡片 */"
"if(level!=='off'){"
"const r=d.alarm_reason||'';"
"if(r.includes('距离'))document.getElementById('card-ultra').classList.add(level==='crit'?'crit':'warn');"
"if(r.includes('空气'))document.getElementById('card-mq135').classList.add(level==='crit'?'crit':'warn');"
"if(r.includes('温度')){document.getElementById('card-dht').classList.add('warn');document.getElementById('v-dht-temp').classList.add('warn-v')}"
"if(r.includes('湿度')){document.getElementById('card-dht').classList.add('warn');document.getElementById('v-dht-humi').classList.add('warn-v')}"
"if(r.includes('门'))document.getElementById('card-light').classList.add('warn');"
"}"
"}"
"function renderSliders(){"
"const t=currentThresholds;"
"if(!t.dist_cm)return;"
"const items=["
"{key:'dist_cm',label:'距离报警(cm)',min:1,max:50,step:0.5,unit:'cm'},"
"{key:'mq135_raw',label:'MQ135 阈值',min:100,max:4095,step:10,unit:'ADC'},"
"{key:'humi_pct',label:'湿度报警(%)',min:10,max:100,step:1,unit:'%'},"
"{key:'temp_c',label:'温度报警(°C)',min:0,max:100,step:0.5,unit:'°C'},"
"{key:'light_raw',label:'光敏阈值',min:100,max:4095,step:10,unit:'ADC'}"
"];"
"let html='';"
"items.forEach(item=>{"
"const v=t[item.key]||0;"
"html+='<div class=\"slider-group\"><label>'+item.label+'</label>';"
"html+='<input type=\"range\" id=\"sl-'+item.key+'\" min=\"'+item.min+'\" max=\"'+item.max+'\" step=\"'+item.step+'\" value=\"'+v+'\" oninput=\"document.getElementById(\\'ni-'+item.key+'\\').value=this.value;document.getElementById(\\'tv-'+item.key+'\\').textContent=this.value\">';"
"html+='<input type=\"number\" id=\"ni-'+item.key+'\" min=\"'+item.min+'\" max=\"'+item.max+'\" step=\"'+item.step+'\" value=\"'+v+'\" style=\"width:70px;text-align:center\" oninput=\"var s=document.getElementById(\\'sl-'+item.key+'\\');s.value=this.value;document.getElementById(\\'tv-'+item.key+'\\').textContent=this.value\">';"
"html+='<span class=\"val\" id=\"tv-'+item.key+'\">'+v+'</span><span style=\"font-size:0.7rem;color:#555;width:30px\">'+item.unit+'</span></div>';"
"});"
"document.getElementById('sliders').innerHTML=html}"
"async function saveThresholds(){"
"const t={};"
"['dist_cm','mq135_raw','humi_pct','temp_c','light_raw'].forEach(k=>{" 
"const el=document.getElementById('sl-'+k);if(el)t[k]=parseFloat(el.value)"
"});"
"try{await fetch('/api/thresholds',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(t)});"
"showToast('✅ 阈值已保存');currentThresholds=t;updateUI();checkAlarm()}catch(e){showToast('❌ 保存失败')}"
"}"
"fetchThresholds();fetchSensors();setInterval(fetchSensors,2000);"
"</script>"
"</body></html>";
