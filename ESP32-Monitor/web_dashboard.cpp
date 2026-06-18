#include "web_dashboard.h"
#include "config.h"

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ESPAsyncWebServer.h>

// ============================================================
// 全局对象
// ============================================================
static AsyncWebServer server(HTTP_PORT);
static AsyncEventSource events(SSE_PATH);

static String deviceIP = "0.0.0.0";
static bool   wifiConnected = false;

// ============================================================
// 内部函数声明
// ============================================================
static void connectWiFi();
static void startMDNS();
static void setupRoutes();
static String buildSensorJSON(const SensorData& data, const AlarmState& alarm);
static String buildAlarmJSON(const AlarmState& alarm);
static String getAlarmLevelText(const AlarmState& alarm);

// ============================================================
// 初始化 Web 子系统
// ============================================================
void initWebServer() {
  // 连接 WiFi
  connectWiFi();

  // mDNS 广播
  startMDNS();

  // 设置路由 + SSE
  setupRoutes();

  // 添加 SSE 事件源
  server.addHandler(&events);

  // 启动服务器
  server.begin();

  Serial.println(F("[WebDashboard] HTTP 服务器已启动"));
  Serial.print(F("[WebDashboard] 访问地址: http://"));
  Serial.print(deviceIP);
  Serial.println(F("/"));
  Serial.print(F("[WebDashboard] mDNS: http://"));
  Serial.print(MDNS_HOSTNAME);
  Serial.println(F(".local/"));
}

// ============================================================
// 推送传感器数据到 SSE 客户端
// ============================================================
void pushSensorSSE(const SensorData& data, const AlarmState& alarm) {
  if (!wifiConnected) return;

  String json = buildSensorJSON(data, alarm);
  events.send(json.c_str(), "sensor", millis());
}

// ============================================================
// 处理 Web 事件（异步服务器内部循环）
// ============================================================
void handleWebEvents() {
  // ESPAsyncWebServer 是异步的，此函数可作为钩子
  // 当前不需要额外处理（事件由后台任务驱动）
}

// ============================================================
// 获取当前 IP
// ============================================================
String getDeviceIP() {
  return deviceIP;
}

// ============================================================
// 内部：WiFi 连接（STA 优先 → AP 降级）
// ============================================================
static void connectWiFi() {
  WiFi.mode(WIFI_AP_STA); // 双模式，支持 AP 降级同时保留 STA 扫描

  if (strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0) {
    // STA 模式：连接到配置的路由器
    Serial.print(F("[WebDashboard] 正在连接 WiFi: "));
    Serial.println(WIFI_SSID);

    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    // 等待连接（最多 5 秒，连接不上立刻降级 AP）
    uint8_t attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 10) {
      delay(500);
      Serial.print(".");
      attempts++;
    }

    if (WiFi.status() == WL_CONNECTED) {
      wifiConnected = true;
      deviceIP = WiFi.localIP().toString();
      Serial.println();
      Serial.print(F("[WebDashboard] WiFi 已连接, IP: "));
      Serial.println(deviceIP);
      return;
    }
    Serial.println();
    Serial.println(F("[WebDashboard] STA 连接失败，降级为 AP 模式"));
  }

  // AP 模式降级
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  deviceIP = WiFi.softAPIP().toString();
  wifiConnected = true;

  Serial.print(F("[WebDashboard] AP 模式已启动, IP: "));
  Serial.println(deviceIP);
  Serial.print(F("[WebDashboard] SSID: "));
  Serial.print(AP_SSID);
  Serial.print(F(", 密码: "));
  Serial.println(AP_PASSWORD);
}

// ============================================================
// 内部：启动 mDNS
// ============================================================
static void startMDNS() {
  if (!MDNS.begin(MDNS_HOSTNAME)) {
    Serial.println(F("[WebDashboard] mDNS 启动失败"));
    return;
  }
  MDNS.addService("http", "tcp", HTTP_PORT);
  Serial.print(F("[WebDashboard] mDNS 已启动: "));
  Serial.print(MDNS_HOSTNAME);
  Serial.println(F(".local"));
}

// ============================================================
// 内部：设置 HTTP 路由
// ============================================================
static void setupRoutes() {
  // 根路径 → 仪表盘 HTML
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
    request->send(200, "text/html", R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>ESP32 3D打印监测终端</title>
<style>
  :root {
    --bg: #0a0e14;
    --card-bg: #141b22;
    --text: #b3c7d6;
    --text-dim: #5c6e7e;
    --accent: #39bae6;
    --accent-glow: rgba(57,186,230,0.3);
    --warn: #ffb454;
    --warn-glow: rgba(255,180,84,0.35);
    --danger: #ff3333;
    --danger-glow: rgba(255,51,51,0.4);
    --ok: #7fd962;
    --ok-glow: rgba(127,217,98,0.25);
    --border: #1e2a36;
    --radius: 10px;
  }

  * { margin:0; padding:0; box-sizing:border-box; }

  body {
    background: var(--bg);
    color: var(--text);
    font-family: 'Courier New', 'Source Code Pro', 'Consolas', monospace;
    min-height: 100vh;
    padding: 16px;
    display: flex;
    flex-direction: column;
    align-items: center;
  }

  /* ---- 头部 ---- */
  .header {
    text-align: center;
    margin-bottom: 10px;
    animation: fadeSlideIn 0.6s ease-out;
  }

  .header h1 {
    font-size: 1.5rem;
    font-weight: 700;
    color: var(--accent);
    text-shadow: 0 0 18px var(--accent-glow);
    letter-spacing: 1px;
    margin-bottom: 4px;
  }

  .header .sub {
    font-size: 0.75rem;
    color: var(--text-dim);
    display: flex;
    gap: 16px;
    justify-content: center;
    flex-wrap: wrap;
  }

  .header .sub span { color: var(--accent); }

  /* ---- 告警横幅 ---- */
  .alarm-banner {
    width: 100%;
    max-width: 720px;
    padding: 10px 16px;
    border-radius: var(--radius);
    margin-bottom: 12px;
    font-size: 0.85rem;
    font-weight: 700;
    text-align: center;
    display: none;
  }

  .alarm-banner.critical {
    display: block;
    background: rgba(255,51,51,0.12);
    border: 1px solid var(--danger);
    color: var(--danger);
    animation: pulseDanger 0.6s ease-in-out infinite alternate;
  }

  .alarm-banner.warning {
    display: block;
    background: rgba(255,180,84,0.1);
    border: 1px solid var(--warn);
    color: var(--warn);
  }

  /* ---- 卡片网格 ---- */
  .grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(200px, 1fr));
    gap: 12px;
    width: 100%;
    max-width: 720px;
  }

  .card {
    background: var(--card-bg);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    padding: 14px 16px;
    transition: border-color 0.4s, box-shadow 0.4s, transform 0.2s;
    animation: cardIn 0.5s ease-out both;
  }

  .card:nth-child(1) { animation-delay: 0.05s; }
  .card:nth-child(2) { animation-delay: 0.10s; }
  .card:nth-child(3) { animation-delay: 0.15s; }
  .card:nth-child(4) { animation-delay: 0.20s; }
  .card:nth-child(5) { animation-delay: 0.25s; }
  .card:nth-child(6) { animation-delay: 0.30s; }

  .card:hover {
    transform: translateY(-2px);
  }

  .card.alarm-critical {
    border-color: var(--danger);
    box-shadow: 0 0 18px var(--danger-glow), inset 0 0 18px rgba(255,51,51,0.06);
    animation: cardIn 0.5s ease-out both, pulseCard 1.2s ease-in-out infinite;
  }

  .card.alarm-warn {
    border-color: var(--warn);
    box-shadow: 0 0 12px var(--warn-glow);
  }

  .card.alarm-ok {
    border-color: var(--ok);
    box-shadow: 0 0 8px var(--ok-glow);
    transition: border-color 0.8s, box-shadow 0.6s;
  }

  .card-icon {
    font-size: 1.4rem;
    margin-bottom: 4px;
  }

  .card-label {
    font-size: 0.7rem;
    color: var(--text-dim);
    text-transform: uppercase;
    letter-spacing: 1.2px;
    margin-bottom: 6px;
  }

  .card-value {
    font-size: 1.6rem;
    font-weight: 700;
    transition: color 0.3s;
  }

  .card-value.alarm-v {
    color: var(--danger);
    text-shadow: 0 0 12px var(--danger-glow);
  }

  .card-value.warn-v {
    color: var(--warn);
    text-shadow: 0 0 8px var(--warn-glow);
  }

  .card-value.ok-v {
    color: var(--ok);
  }

  .card-unit {
    font-size: 0.7rem;
    color: var(--text-dim);
    margin-left: 2px;
  }

  .card-extra {
    font-size: 0.7rem;
    color: var(--text-dim);
    margin-top: 4px;
  }

  /* 更新闪烁效果 */
  .flash {
    animation: flashUpdate 0.35s ease-out;
  }

  /* ---- 状态栏 ---- */
  .status-bar {
    margin-top: 14px;
    font-size: 0.7rem;
    color: var(--text-dim);
    text-align: center;
    animation: fadeSlideIn 0.8s ease-out;
  }

  .status-bar .dot {
    display: inline-block;
    width: 7px;
    height: 7px;
    border-radius: 50%;
    background: var(--ok);
    margin-right: 5px;
    box-shadow: 0 0 6px var(--ok-glow);
    animation: pulseDot 2s ease-in-out infinite;
  }

  /* ---- 关键帧动画 ---- */
  @keyframes fadeSlideIn {
    from { opacity: 0; transform: translateY(-12px); }
    to   { opacity: 1; transform: translateY(0); }
  }

  @keyframes cardIn {
    from { opacity: 0; transform: translateY(16px) scale(0.96); }
    to   { opacity: 1; transform: translateY(0) scale(1); }
  }

  @keyframes pulseDanger {
    from { opacity: 1; }
    to   { opacity: 0.65; }
  }

  @keyframes pulseCard {
    0%, 100% { box-shadow: 0 0 18px var(--danger-glow), inset 0 0 18px rgba(255,51,51,0.06); }
    50%      { box-shadow: 0 0 30px var(--danger-glow), inset 0 0 28px rgba(255,51,51,0.1); }
  }

  @keyframes pulseDot {
    0%, 100% { opacity: 1; }
    50%      { opacity: 0.35; }
  }

  @keyframes flashUpdate {
    0%   { filter: brightness(1.8); }
    100% { filter: brightness(1); }
  }

  /* 响应式 */
  @media (max-width: 480px) {
    .grid { grid-template-columns: 1fr 1fr; }
    .card-value { font-size: 1.3rem; }
    .header h1 { font-size: 1.2rem; }
  }
</style>
</head>
<body>

<div class="header">
  <h1>ESP32 3D打印监测终端</h1>
  <div class="sub">
    mDNS: <span>esp32-monitor.local</span>
    &bull; 刷新: <span id="status-dot" class="dot"></span>
  </div>
</div>

<div id="alarm-banner" class="alarm-banner">系统正常</div>

<div class="grid">

  <!-- 超声波距离 -->
  <div class="card alarm-ok" id="card-distance">
    <div class="card-icon">&#x1F4CF;</div>
    <div class="card-label">热床距离</div>
    <div class="card-value ok-v" id="val-distance">--</div>
    <div class="card-unit">cm</div>
    <div class="card-extra" id="extra-distance"></div>
  </div>

  <!-- DHT11 温度 -->
  <div class="card alarm-ok" id="card-dhttemp">
    <div class="card-icon">&#x1F321;</div>
    <div class="card-label">防潮仓温度</div>
    <div class="card-value ok-v" id="val-dhttemp">--</div>
    <div class="card-unit">&deg;C</div>
    <div class="card-extra" id="extra-dhttemp"></div>
  </div>

  <!-- DHT11 湿度 -->
  <div class="card alarm-ok" id="card-humidity">
    <div class="card-icon">&#x1F4A7;</div>
    <div class="card-label">防潮仓湿度</div>
    <div class="card-value ok-v" id="val-humidity">--</div>
    <div class="card-unit">%RH</div>
    <div class="card-extra" id="extra-humidity"></div>
  </div>

  <!-- DS18B20 机身温度 -->
  <div class="card alarm-ok" id="card-bodytemp">
    <div class="card-icon">&#x1F3ED;</div>
    <div class="card-label">机身温度</div>
    <div class="card-value ok-v" id="val-bodytemp">--</div>
    <div class="card-unit">&deg;C</div>
    <div class="card-extra" id="extra-bodytemp"></div>
  </div>

  <!-- MQ135 空气质量 -->
  <div class="card alarm-ok" id="card-mq135">
    <div class="card-icon">&#x1F32C;</div>
    <div class="card-label">空气质量</div>
    <div class="card-value ok-v" id="val-mq135">--</div>
    <div class="card-unit">raw</div>
    <div class="card-extra" id="extra-mq135"></div>
  </div>

  <!-- 光敏 / 仓门 -->
  <div class="card alarm-ok" id="card-light">
    <div class="card-icon">&#x1F6AA;</div>
    <div class="card-label">仓门状态</div>
    <div class="card-value ok-v" id="val-light">--</div>
    <div class="card-unit"></div>
    <div class="card-extra" id="extra-light"></div>
  </div>

</div>

<div class="status-bar" id="footer">
  最后更新: <span id="last-update">--</span>
  &bull; IP: <span id="device-ip">--</span>
</div>

<script>
  let lastUpdateEl  = document.getElementById('last-update');
  let deviceIpEl    = document.getElementById('device-ip');
  let alarmBanner   = document.getElementById('alarm-banner');
  let statusDot     = document.getElementById('status-dot');

  // SSE 连接
  const evtSource = new EventSource('/events');

  evtSource.addEventListener('sensor', function(e) {
    const data = JSON.parse(e.data);
    updateDashboard(data);
    // 闪烁指示点
    statusDot.style.animation = 'none';
    void statusDot.offsetWidth;
    statusDot.style.animation = 'pulseDot 2s ease-in-out infinite';
  });

  evtSource.onerror = function() {
    console.warn('SSE 连接中断，3秒后重连...');
  };

  function updateDashboard(d) {
    const now = new Date().toLocaleTimeString('zh-CN');
    lastUpdateEl.textContent = now;
    deviceIpEl.textContent = d.ip || '--';

    // 告警横幅
    updateAlarmBanner(d.alarmLevel, d.alarmSources);

    // --- 超声波 ---
    updateCard('distance', d.distance, 'cm',
               d.distanceAlarm,
               d.distance < 10 ? '危险: 即将碰撞!' :
               (d.distance < 20 ? '注意: 距离较近' : '安全距离'));

    // --- DHT11 温度 ---
    updateCard('dhttemp', d.dhtTemp, 'C',
               d.dhtTempAlarm,
               d.dhtTempAlarm ? '温度偏高!' : '正常');

    // --- DHT11 湿度 ---
    updateCard('humidity', d.dhtHumidity, '%RH',
               d.humidityAlarm,
               d.humidityAlarm ? '湿度过高, 耗材受潮风险!' : '湿度正常');

    // --- DS18B20 机身温度 ---
    updateCard('bodytemp', d.bodyTemp, 'C',
               d.bodyTempAlarm,
               d.bodyTempAlarm ? '机身过热!' : '运行温度正常');

    // --- MQ135 ---
    updateCard('mq135', d.mq135, 'raw',
               d.mq135Alarm,
               d.mq135Alarm ? '空气质量差! VOCs超标' : '空气质量良好');

    // --- 光敏 / 仓门 ---
    updateLightCard(d.doorOpen);
  }

  function updateCard(id, value, unit, isAlarm, extraText) {
    const card  = document.getElementById('card-' + id);
    const valEl = document.getElementById('val-' + id);
    const extEl = document.getElementById('extra-' + id);

    if (value === undefined || value === null || isNaN(value)) {
      valEl.textContent = '--';
      setCardAlarm(card, valEl, false, false);
    } else {
      valEl.textContent = (typeof value === 'number') ? value.toFixed(1) : value;
      setCardAlarm(card, valEl, isAlarm, false);
    }

    if (extEl) extEl.textContent = extraText || '';

    // 更新闪烁
    valEl.classList.add('flash');
    setTimeout(() => valEl.classList.remove('flash'), 350);
  }

  function updateLightCard(doorOpen) {
    const card  = document.getElementById('card-light');
    const valEl = document.getElementById('val-light');
    const extEl = document.getElementById('extra-light');

    valEl.textContent = doorOpen ? '已打开' : '已关闭';
    setCardAlarm(card, valEl, doorOpen, true);
    if (extEl) extEl.textContent = doorOpen ? '检查防潮仓!' : '密封正常';

    valEl.classList.add('flash');
    setTimeout(() => valEl.classList.remove('flash'), 350);
  }

  function setCardAlarm(card, valEl, isAlarm, isWarn) {
    card.classList.remove('alarm-critical', 'alarm-warn', 'alarm-ok');
    valEl.classList.remove('alarm-v', 'warn-v', 'ok-v');

    if (isAlarm) {
      card.classList.add('alarm-critical');
      valEl.classList.add('alarm-v');
    } else if (isWarn) {
      card.classList.add('alarm-warn');
      valEl.classList.add('warn-v');
    } else {
      card.classList.add('alarm-ok');
      valEl.classList.add('ok-v');
    }
  }

  function updateAlarmBanner(level, sources) {
    alarmBanner.classList.remove('critical', 'warning');

    if (level === 'CRITICAL') {
      let srcText = [];
      if (sources & 1)  srcText.push('碰撞风险');
      if (sources & 2)  srcText.push('空气质量');
      alarmBanner.textContent = '紧急告警: ' + srcText.join(', ');
      alarmBanner.classList.add('critical');
    } else if (level === 'WARN') {
      let srcText = [];
      if (sources & 4)  srcText.push('湿度超标');
      if (sources & 8)  srcText.push('温度偏高');
      if (sources & 16) srcText.push('机身过热');
      if (sources & 32) srcText.push('仓门打开');
      alarmBanner.textContent = '警告: ' + srcText.join(', ');
      alarmBanner.classList.add('warning');
    } else {
      alarmBanner.textContent = '系统正常';
      alarmBanner.style.display = 'none';
      return;
    }
    alarmBanner.style.display = 'block';
  }
</script>
</body>
</html>
)rawliteral");
  });

  // 健康检查端点
  server.on("/health", HTTP_GET, [](AsyncWebServerRequest* request) {
    request->send(200, "application/json", "{\"status\":\"ok\"}");
  });

  // 404
  server.onNotFound([](AsyncWebServerRequest* request) {
    request->send(404, "text/plain", "404 Not Found");
  });
}

// ============================================================
// 内部：构建传感器 JSON（SSE 推送格式）
// ============================================================
static String buildSensorJSON(const SensorData& data, const AlarmState& alarm) {
  String json = "{";
  json += "\"ip\":\"" + deviceIP + "\",";

  // 超声波
  if (data.ultraValid) {
    json += "\"distance\":" + String(data.distanceCm, 1) + ",";
    json += "\"distanceAlarm\":" + String((alarm.sources & SRC_DISTANCE) ? "true" : "false") + ",";
  } else {
    json += "\"distance\":null,\"distanceAlarm\":false,";
  }

  // DHT11 温度
  if (data.dhtValid) {
    json += "\"dhtTemp\":" + String(data.dhtTemp, 1) + ",";
    json += "\"dhtTempAlarm\":" + String((alarm.sources & SRC_TEMP) ? "true" : "false") + ",";
  } else {
    json += "\"dhtTemp\":null,\"dhtTempAlarm\":false,";
  }

  // DHT11 湿度
  if (data.dhtValid) {
    json += "\"dhtHumidity\":" + String(data.dhtHumidity, 1) + ",";
    json += "\"humidityAlarm\":" + String((alarm.sources & SRC_HUMIDITY) ? "true" : "false") + ",";
  } else {
    json += "\"dhtHumidity\":null,\"humidityAlarm\":false,";
  }

  // DS18B20 机身温度
  if (data.dsValid) {
    json += "\"bodyTemp\":" + String(data.bodyTemp, 1) + ",";
    json += "\"bodyTempAlarm\":" + String((alarm.sources & SRC_BODY_TEMP) ? "true" : "false") + ",";
  } else {
    json += "\"bodyTemp\":null,\"bodyTempAlarm\":false,";
  }

  // MQ135
  json += "\"mq135\":" + String(data.mq135Raw) + ",";
  json += "\"mq135Alarm\":" + String((alarm.sources & SRC_MQ135) ? "true" : "false") + ",";

  // 光敏 / 仓门
  json += "\"lightRaw\":" + String(data.lightRaw) + ",";
  json += "\"doorOpen\":" + String(data.doorOpen ? "true" : "false") + ",";

  // 告警汇总
  json += "\"alarmLevel\":\"" + getAlarmLevelText(alarm) + "\",";
  json += "\"alarmSources\":" + String(alarm.sources) + ",";

  // 时间戳
  json += "\"ts\":" + String(millis());
  json += "}";

  return json;
}

// ============================================================
// 内部：告警级别文本
// ============================================================
static String getAlarmLevelText(const AlarmState& alarm) {
  switch (alarm.level) {
    case ALARM_CRITICAL: return "CRITICAL";
    case ALARM_WARN:     return "WARN";
    default:             return "OK";
  }
}
