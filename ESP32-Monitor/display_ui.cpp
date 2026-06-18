#include "display_ui.h"
#include "config.h"

// ============================================================
// SSD1306 128x64 I2C 裸驱动 (GPIO 位脉冲)
// 零依赖, 完全自包含, 每步校验 ACK
// ============================================================
#define SW  128
#define SH  64
#define ADDR 0x3C

static uint8_t fb[SW * (SH / 8)];  // 帧缓冲 1024 字节

// ---------- GPIO 位脉冲 I2C ----------
#define SDA PIN_OLED_SDA  // 21
#define SCL PIN_OLED_SCL  // 22

static void sda_o() { pinMode(SDA, OUTPUT); }
static void scl_o() { pinMode(SCL, OUTPUT); }
static void sda_i() { pinMode(SDA, INPUT); }
static void sda_h() { digitalWrite(SDA, HIGH); }
static void sda_l() { digitalWrite(SDA, LOW); }
static void scl_h() { digitalWrite(SCL, HIGH); }
static void scl_l() { digitalWrite(SCL, LOW); }
static int  sda_r() { return digitalRead(SDA); }
static void dly()   { delayMicroseconds(5); }  // ~100kHz

static void bus_reset() {
  // 彻底复位 I2C 总线: 9 个时钟脉冲 + STOP
  sda_o(); scl_o();
  sda_h(); scl_h(); dly();
  for (int i = 0; i < 9; i++) { scl_l(); dly(); scl_h(); dly(); }
  sda_l(); dly();
  scl_h(); dly();
  sda_h(); dly();
}

static void start() {
  sda_h(); scl_h(); dly();
  sda_l(); dly();
  scl_l(); dly();
}

static void stop() {
  sda_l(); dly();
  scl_h(); dly();
  sda_h(); dly();
}

static bool write_byte(uint8_t b) {
  for (int i = 7; i >= 0; i--) {
    if (b & (1 << i)) sda_h(); else sda_l();
    dly(); scl_h(); dly(); scl_l();
  }
  // 读 ACK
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

static bool probe() {
  start();
  bool ack = write_byte(ADDR << 1);
  stop();
  return ack;
}

// ---------- SSD1306 初始化 ----------
static bool oled_init() {
  // 命令序列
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

  // 全白测试 (2 秒)
  memset(fb, 0xFF, sizeof(fb));
  send_cmd(0x20); send_cmd(0x02);
  bool ok = true;
  for (int p = 0; p < 8; p++) {
    send_cmd(0xB0 | p); send_cmd(0x00); send_cmd(0x10);
    if (!send_data(fb + p * SW, SW)) {
      Serial.printf("[OLED] 第%d页写入失败!\n", p); ok = false;
    }
  }
  Serial.println(ok ? F("[OLED] 全白测试完成 → 屏幕应全白 2 秒") :
                      F("[OLED] 数据写入有 ACK 失败"));
  delay(2000);

  // 清屏
  memset(fb, 0, sizeof(fb));
  send_cmd(0x20); send_cmd(0x02);
  for (int p = 0; p < 8; p++) {
    send_cmd(0xB0 | p); send_cmd(0x00); send_cmd(0x10);
    send_data(fb + p * SW, SW);
  }
  return ok;
}

static void flush() {
  send_cmd(0x20); send_cmd(0x02);
  for (int p = 0; p < 8; p++) {
    send_cmd(0xB0 | p); send_cmd(0x00); send_cmd(0x10);
    send_data(fb + p * SW, SW);
  }
}

// ---------- 6x8 ASCII 字库 (0x20-0x7E) ----------
static const uint8_t FONT[95][6] PROGMEM = {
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

// ---------- 帧缓冲绘图 ----------
static void pixel(int x, int y, bool on) {
  if ((unsigned)x >= SW || (unsigned)y >= SH) return;
  if (on) fb[x + (y >> 3) * SW] |=  (1 << (y & 7));
  else    fb[x + (y >> 3) * SW] &= ~(1 << (y & 7));
}

static void pchar(int x, int y, char c) {
  if (c < 0x20 || c > 0x7E) c = 0x20;
  const uint8_t* g = FONT[c - 0x20];
  for (int col = 0; col < 6; col++)
    for (int row = 0; row < 8; row++)
      pixel(x + col, y + row, pgm_read_byte(&g[col]) & (1 << row));
}

static void pstr(int x, int y, const char* s) {
  while (*s) { pchar(x, y, *s++); x += 6; }
}

static void pstr_P(int x, int y, const char* s) {
  char c; while ((c = pgm_read_byte(s++))) { pchar(x, y, c); x += 6; }
}

static void rect(int x, int y, int w, int h, bool on) {
  for (int dy = 0; dy < h; dy++)
    for (int dx = 0; dx < w; dx++)
      pixel(x + dx, y + dy, on);
}

static void cls() { memset(fb, 0, sizeof(fb)); }

// ============================================================
// 菜单状态
// ============================================================
static MenuPage    page = PAGE_MAIN;
static JoystickDir lastDir;
static unsigned long lastJoyT, lastRenderT;
static bool          joyHeld, joyDone, ok;
static uint32_t      renders;

// 前向声明
static JoystickDir readJoystick(const SensorData& d);
static void navigateMenu(JoystickDir dir);
static void renderMainPage(const SensorData& d, const AlarmState& a);
static void renderDhtDetail(const SensorData& d);
static void renderDsDetail(const SensorData& d);
static void renderUltraDetail(const SensorData& d);
static void renderMqDetail(const SensorData& d);
static void renderLightDetail(const SensorData& d);
static void renderAlarmStatus(const AlarmState& a);
static const char* pageTitle(MenuPage p);
static void drawTitle(const char* t);
static void drawPageIndicator();

// ============================================================
// initDisplay - 强制复位 I2C 总线后初始化
// ============================================================
void initDisplay() {
  Serial.println(F("[OLED] 开始初始化 (GPIO 位脉冲)"));
  Serial.printf("[OLED] SDA=GPIO%d SCL=GPIO%d\n", SDA, SCL);

  // 1) 强制复位 I2C 总线 (清除任何残留状态)
  bus_reset();
  delay(10);

  // 2) 探测设备
  bool ack = probe();
  Serial.println(ack ? F("[OLED] 探测: ACK @ 0x3C ✓") :
                       F("[OLED] 探测: NACK @ 0x3C ✗"));
  if (!ack) {
    // 再试一次 bus reset
    bus_reset(); delay(10);
    ack = probe();
    Serial.println(ack ? F("[OLED] 重试后 ACK ✓") : F("[OLED] 重试仍 NACK ✗"));
  }
  if (!ack) { ok = false; return; }

  // 3) SSD1306 初始化 + 全白测试
  ok = oled_init();
  if (!ok) return;

  // 4) 启动画面
  cls();
  pstr_P(25, 20, PSTR("ESP32 Monitor"));
  pstr_P(28, 40, PSTR("Booting..."));
  flush();
  delay(800);
  Serial.println(F("[OLED] 就绪"));
}

// ============================================================
// updateUI
// ============================================================
void updateUI(const SensorData& d, const AlarmState& a) {
  if (!ok) return;
  unsigned long t = millis();
  if (t - lastRenderT < DISPLAY_REFRESH_INTERVAL_MS) return;
  lastRenderT = t;

  if (++renders == 1) Serial.printf("[OLED] 首次渲染 页面=%d\n", page);

  JoystickDir j = readJoystick(d);
  if (j) {
    if (j != lastDir) { navigateMenu(j); lastDir = j; lastJoyT = t; joyHeld = false; joyDone = true; }
    else if (!joyDone && t - lastJoyT > JOYSTICK_HOLD_DELAY_MS) { navigateMenu(j); lastJoyT = t; joyHeld = true; }
  } else { lastDir = JOY_NONE; joyHeld = false; joyDone = false; }

  cls();
  switch (page) {
    case PAGE_MAIN:            renderMainPage(d, a); break;
    case PAGE_DETAIL_DHT:      renderDhtDetail(d);   break;
    case PAGE_DETAIL_DS18B20:  renderDsDetail(d);    break;
    case PAGE_DETAIL_ULTRASONIC: renderUltraDetail(d); break;
    case PAGE_DETAIL_MQ135:    renderMqDetail(d);    break;
    case PAGE_DETAIL_LIGHT:    renderLightDetail(d); break;
    case PAGE_ALARM_STATUS:    renderAlarmStatus(a); break;
    default: break;
  }
  flush();
}

MenuPage getCurrentPage() { return page; }

// ---------- 摇杆 / 导航 ----------
static JoystickDir readJoystick(const SensorData& d) {
  if (d.joyPressed) return JOY_PRESS;
  int dx = (int)d.joyX - JOYSTICK_CENTER, dy = (int)d.joyY - JOYSTICK_CENTER;
  if (abs(dy) > abs(dx)) {
    if (dy < -JOYSTICK_DEADZONE) return JOY_UP;
    if (dy >  JOYSTICK_DEADZONE) return JOY_DOWN;
  } else {
    if (dx < -JOYSTICK_DEADZONE) return JOY_LEFT;
    if (dx >  JOYSTICK_DEADZONE) return JOY_RIGHT;
  }
  return JOY_NONE;
}

static void navigateMenu(JoystickDir dir) {
  switch (dir) {
    case JOY_UP: case JOY_RIGHT: {
      uint8_t n = page + 1; if (n >= PAGE_COUNT) n = 0; page = (MenuPage)n; break; }
    case JOY_DOWN: case JOY_LEFT: {
      int8_t p = page - 1; if (p < 0) p = PAGE_COUNT - 1; page = (MenuPage)p; break; }
    case JOY_PRESS: page = PAGE_MAIN; break;
    default: break;
  }
}

// ---------- 标题 ----------
static const char* pageTitle(MenuPage p) {
  switch (p) {
    case PAGE_MAIN: return "== Main Dashboard ==";
    case PAGE_DETAIL_DHT: return "-- DHT11 Temp/Humi --";
    case PAGE_DETAIL_DS18B20: return "-- DS18B20 BodyTemp --";
    case PAGE_DETAIL_ULTRASONIC: return "-- HC-SR04 Distance --";
    case PAGE_DETAIL_MQ135: return "-- MQ135 Air Quality --";
    case PAGE_DETAIL_LIGHT: return "-- Light/Door Sensor --";
    case PAGE_ALARM_STATUS: return "** ALARM STATUS **";
    default: return "";
  }
}

static void drawTitle(const char* t) { pstr(0, 0, t); rect(0, 9, SW, 1, true); }
static void drawPageIndicator() {
  char b[12]; snprintf(b, sizeof(b), "%d/%d", page + 1, PAGE_COUNT); pstr(106, 0, b);
}

// ---------- 渲染页面 ----------
static void renderMainPage(const SensorData& d, const AlarmState& a) {
  drawTitle(pageTitle(PAGE_MAIN)); drawPageIndicator();
  int y = 12; char b[32];

  if (a.level == ALARM_CRITICAL) { pstr_P(0,y,PSTR("!!! ALARM !!!")); y+=10; }
  else if (a.level == ALARM_WARN) { pstr_P(0,y,PSTR("!! WARNING !!")); y+=10; }

  snprintf(b,sizeof(b), d.dhtValid?"DHT: %.1fC %.1f%%":"DHT: -- err", d.dhtTemp, d.dhtHumidity);
  pstr(0,y,b); y+=9;
  snprintf(b,sizeof(b), d.dsValid?"Body: %.1fC":"Body: --", d.bodyTemp);
  pstr(0,y,b); y+=9;
  snprintf(b,sizeof(b), d.ultraValid?"Dist: %.1f cm":"Dist: --", d.distanceCm);
  pstr(0,y,b); y+=9;
  snprintf(b,sizeof(b),"MQ135: %u", d.mq135Raw);
  pstr(0,y,b); pstr(64,y, d.doorOpen?"Door:OPEN":"Door:OK");
}

static void renderDhtDetail(const SensorData& d) {
  drawTitle(pageTitle(PAGE_DETAIL_DHT)); drawPageIndicator();
  int y=22; char b[24];
  if(d.dhtValid){snprintf(b,sizeof(b),"%.1f C",d.dhtTemp);pstr(5,y,b);y+=18;
    snprintf(b,sizeof(b),"%.1f %%",d.dhtHumidity);pstr(5,y,b);}
  else pstr_P(5,y,PSTR("Read Error!"));
  pstr_P(5,56,PSTR("Press to return"));
}

static void renderDsDetail(const SensorData& d) {
  drawTitle(pageTitle(PAGE_DETAIL_DS18B20)); drawPageIndicator();
  if(d.dsValid){char b[20];snprintf(b,sizeof(b),"%.2f C",d.bodyTemp);pstr(20,28,b);
    pstr(20,46,d.bodyTemp>ALARM_BODY_TEMP_C?"OVERHEAT!":"Normal");}
  else pstr_P(10,28,PSTR("Read Error!"));
  pstr_P(5,56,PSTR("Press to return"));
}

static void renderUltraDetail(const SensorData& d) {
  drawTitle(pageTitle(PAGE_DETAIL_ULTRASONIC)); drawPageIndicator();
  if(d.ultraValid){char b[20];snprintf(b,sizeof(b),"%.1f cm",d.distanceCm);pstr(20,28,b);
    pstr(20,46,d.distanceCm<ALARM_DISTANCE_CM?"DANGER!":"Safe");}
  else pstr_P(10,28,PSTR("No echo"));
  pstr_P(5,56,PSTR("Press to return"));
}

static void renderMqDetail(const SensorData& d) {
  drawTitle(pageTitle(PAGE_DETAIL_MQ135)); drawPageIndicator();
  char b[24];
  snprintf(b,sizeof(b),"Raw: %u",d.mq135Raw);pstr(5,22,b);
  snprintf(b,sizeof(b),"%.3fV",d.mq135Voltage);pstr(5,40,b);
  pstr(5,56,d.mq135Raw>ALARM_MQ135_RAW?"Air: BAD!":"Air: OK");
  pstr_P(80,56,PSTR("Return"));
}

static void renderLightDetail(const SensorData& d) {
  drawTitle(pageTitle(PAGE_DETAIL_LIGHT)); drawPageIndicator();
  char b[24];snprintf(b,sizeof(b),"Light: %u",d.lightRaw);pstr(5,24,b);
  pstr(5,42,d.doorOpen?"Door: OPEN":"Door: CLOSED");
  pstr_P(5,56,PSTR("Press to return"));
}

static void renderAlarmStatus(const AlarmState& a) {
  drawTitle(pageTitle(PAGE_ALARM_STATUS)); drawPageIndicator();
  if(!a.sources){pstr_P(15,30,PSTR("All Systems Normal"));pstr_P(5,56,PSTR("Press to return"));return;}
  int y=12;
  if(a.sources&SRC_DISTANCE) {pstr_P(0,y,PSTR("[!] Distance"));y+=9;}
  if(a.sources&SRC_MQ135)    {pstr_P(0,y,PSTR("[!] Air Quality"));y+=9;}
  if(a.sources&SRC_HUMIDITY) {pstr_P(0,y,PSTR("[!] Humidity"));y+=9;}
  if(a.sources&SRC_TEMP)     {pstr_P(0,y,PSTR("[!] DHT Temp"));y+=9;}
  if(a.sources&SRC_BODY_TEMP){pstr_P(0,y,PSTR("[!] Body Temp"));y+=9;}
  if(a.sources&SRC_DOOR)     {pstr_P(0,y,PSTR("[!] Door Open"));y+=9;}
  pstr_P(5,56,PSTR("Press to return"));
}
