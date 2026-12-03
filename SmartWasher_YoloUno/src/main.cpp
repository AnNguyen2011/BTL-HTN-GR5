#include <Arduino.h>
/*
 * =====================================================================
 *  MÁY GIẶT SẤY THÔNG MINH - firmware cho Yolo UNO (ESP32-S3, OhStem)
 *  Kết nối CoreIoT (app.coreiot.io) qua MQTT, dùng lại nguyên dashboard
 *  washer_dryer_dashboard.json (cùng tên trường telemetry, cùng lệnh RPC).
 * ---------------------------------------------------------------------
 *  Cài đặt Arduino IDE:
 *   - Board: "Yolo UNO (ESP32-S3)" trong gói "OhStem Boards" (URL:
 *     https://raw.githubusercontent.com/AITT-VN/ohstem_arduino_board/main/package_xcon_index.json)
 *   - Tools > USB CDC On Boot: Enabled (để xem Serial Monitor qua cổng USB)
 *   - Thư viện (Library Manager): "PubSubClient" (Nick O'Leary), "ArduinoJson" 7.x (Benoit Blanchon)
 *  Cấu hình WiFi + Access Token: sửa 3 dòng bên dưới, HOẶC không sửa code mà gõ trong Serial Monitor
 *  (115200 baud, chọn "Newline"); cấu hình được lưu vào bộ nhớ NVS của chip, khởi động lại vẫn còn:
 *     wifi TEN_WIFI|MAT_KHAU        token ACCESS_TOKEN        config        restart
 * =====================================================================
 */
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <Preferences.h>
#include "washer_core.h"
#include "wd_text_vi.h"
#include "wd_app.h"
#include "board_pins.h"

// ============================== CẤU HÌNH - CHỈ CẦN SỬA Ở ĐÂY ==============================
const char *WIFI_SSID     = "";
const char *WIFI_PASSWORD = "";
const char *ACCESS_TOKEN  = "";
const char *COREIOT_HOST  = "app.coreiot.io";
const uint16_t COREIOT_PORT = 1883;
const long TZ_OFFSET_S = 7 * 3600;            // giờ Việt Nam (UTC+7)
const float DEFAULT_TIME_SCALE = 20.0f;       // 1 giây thực = 20 giây mô phỏng
const uint32_t TELEMETRY_MS = 2000, FULL_SNAPSHOT_MS = 30000;
// ==========================================================================================

using namespace wd;

// Chân Yolo UNO (theo variants/yolo_uno/pins_arduino.h của gói OhStem)
const uint8_t PIN_STATUS_LED = LED_BUILTIN;   // D13 = GPIO48: trạng thái kết nối CoreIoT
#ifdef RGB_LED
const uint8_t PIN_RGB = RGB_LED;              // GPIO45: LED RGB trên bo mạch = đèn trạng thái máy
#else
const uint8_t PIN_RGB = 45;
#endif

// Khai báo trước các hàm (để biên dịch được với mọi phiên bản Arduino IDE / arduino-cli)
uint32_t rtcLocal();
uint64_t nowMs();
void rgb(uint8_t r, uint8_t g, uint8_t b);
void sendTelemetry(bool forceFull);
void onMqtt(char *topic, byte *payload, unsigned int len);
void mqttConnect();
void readSerial();
bool configCommand(char *line);
void loadConfig();
void rpcLocal(const char *method, const char *paramsJson);
void updateOutputs();
void setup();
void loop();

WiFiClient net;
PubSubClient mqtt(net);
Preferences prefs;
char cfgSsid[33], cfgPass[65], cfgToken[65];   // cấu hình đang dùng (NVS ưu tiên hơn hằng số trong code)
uint32_t rtcLocal() {                          // đồng hồ thời gian thực (NTP), 0 nếu chưa đồng bộ
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)(t + TZ_OFFSET_S) : 0;
}
WasherDryer machine(rtcLocal, false);        // khởi tạo thật trong setup() (FPU chưa sẵn sàng lúc này)
App app(machine);

JsonDocument lastSent;
uint32_t lastTick, nextTelemetry, nextFull, nextMqttTry, beepUntil;
bool publishNow = false;
char outBuf[12288];

// ------------------------------------------------------------- tiện ích
uint64_t nowMs() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint64_t)t * 1000ULL + millis() % 1000 : 0;
}

void rgb(uint8_t r, uint8_t g, uint8_t b) {
#if defined(WD_QEMU_TEST)
  (void)r; (void)g; (void)b;                   // QEMU không giả lập RMT (LED RGB) -> bỏ qua khi chạy thử
#elif defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(PIN_RGB, r, g, b);
#else
  neopixelWrite(PIN_RGB, r, g, b);
#endif
}

// ------------------------------------------------------------- gửi telemetry
void sendTelemetry(bool forceFull) {
  JsonDocument cur; app.telemetry(cur.to<JsonObject>());
  if (!mqtt.connected()) return;               // sự kiện vẫn nằm trong hàng đợi (tối đa 40 sự kiện mới nhất)
  uint32_t now = millis();
  bool full = forceFull || (int32_t)(now - nextFull) >= 0;
  if (full) nextFull = now + FULL_SNAPSHOT_MS;
  uint64_t ts = nowMs();

  JsonDocument doc; JsonArray recs = doc.to<JsonArray>();
  if (ts) {
    app.eventRecords(recs, ts);               // mỗi sự kiện 1 timestamp riêng
  } else {                                    // chưa có giờ NTP -> gửi từng sự kiện một bản tin để không ghi đè nhau
    JsonDocument ev; JsonArray ea = ev.to<JsonArray>(); app.eventRecords(ea, 0);
    for (JsonObject r : ea) { serializeJson(r["values"], outBuf, sizeof outBuf); mqtt.publish("v1/devices/me/telemetry", outBuf); }
  }
  JsonDocument changed; JsonObject ch = changed.to<JsonObject>();
  size_t n = App::changedFields(cur.as<JsonObjectConst>(), lastSent, ch, full);
  if (n) {
    if (ts) { JsonObject r = recs.add<JsonObject>(); r["ts"] = ts; r["values"] = ch; }
    else { serializeJson(ch, outBuf, sizeof outBuf); mqtt.publish("v1/devices/me/telemetry", outBuf); }
  }
  if (recs.size()) {
    size_t len = serializeJson(doc, outBuf, sizeof outBuf);
    if (len >= sizeof outBuf - 1) Serial.println(F("[MQTT] Bản tin quá lớn, bỏ qua"));
    else if (!mqtt.publish("v1/devices/me/telemetry", outBuf)) Serial.println(F("[MQTT] Gửi telemetry thất bại"));
  }
}

// ------------------------------------------------------------- MQTT
void onMqtt(char *topic, byte *payload, unsigned int len) {
  JsonDocument msg;
  if (deserializeJson(msg, payload, len) != DeserializationError::Ok) msg.to<JsonObject>();
  if (!strncmp(topic, "v1/devices/me/rpc/request/", 26)) {
    const char *reqId = topic + 26;
    JsonDocument resp;
    app.handleRpc(msg["method"].as<const char *>(), msg["params"], resp);
    Serial.printf("[NÚT %s] %-40s -> %s | trạng thái: %s\n", app.cmd_time, app.cmd_vi,
                  app.cmd_ok ? "✔ OK" : app.cmd_result, STATE_VI[machine.state]);
    char topicOut[64]; snprintf(topicOut, sizeof topicOut, "v1/devices/me/rpc/response/%s", reqId);
    serializeJson(resp, outBuf, sizeof outBuf);
    mqtt.publish(topicOut, outBuf);
        publishNow = true;                          // cập nhật dashboard ngay
  } else if (!strcmp(topic, "v1/devices/me/attributes")) {
    app.applyShared(msg.as<JsonObjectConst>());
  } else if (!strncmp(topic, "v1/devices/me/attributes/response/", 34)) {
    app.applyShared(msg["shared"].as<JsonObjectConst>());
  }
}

void mqttConnect() {
  if (mqtt.connected() || WiFi.status() != WL_CONNECTED) return;
  if ((int32_t)(millis() - nextMqttTry) < 0) return;
  nextMqttTry = millis() + 5000;
  Serial.printf("[MQTT] Kết nối %s:%u ...\n", COREIOT_HOST, COREIOT_PORT);
  String id = "yolo-uno-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  if (!strlen(cfgToken) || strstr(cfgToken, "PASTE")) {
    static bool warned = false;
    if (!warned) { warned = true; Serial.println(F("[MQTT] Chưa có Access Token: gõ  token <ACCESS_TOKEN>  rồi  restart")); }
    return;
  }
  if (!mqtt.connect(id.c_str(), cfgToken, nullptr)) {
    Serial.printf("[MQTT] Thất bại (rc=%d). Kiểm tra ACCESS_TOKEN / host.\n", mqtt.state());
    nextMqttTry = millis() + 30000;             // thử lại thưa để nút/đèn/LCD không bị chặn liên tục
    return;
  }
  Serial.println(F("[MQTT] Đã kết nối CoreIoT."));
  mqtt.subscribe("v1/devices/me/rpc/request/+", 1);
  mqtt.subscribe("v1/devices/me/attributes", 1);
  mqtt.subscribe("v1/devices/me/attributes/response/+", 1);
  JsonDocument attr;
  attr["model"] = "WD-YOLO-UNO"; attr["firmware"] = "1.3.0"; attr["board"] = "Yolo UNO (ESP32-S3)";
  attr["programs"] = "quick15,normal45,full90,blanket120,wash30,dry40";
  attr["drum_capacity_l"] = DRUM_CAPACITY_L;
  serializeJson(attr, outBuf, sizeof outBuf);
  mqtt.publish("v1/devices/me/attributes", outBuf);
  mqtt.publish("v1/devices/me/attributes/request/1", "{\"sharedKeys\":\"washTemp,dryTemp,spinSpeed,timeScale\"}");
  lastSent.clear();
  sendTelemetry(true);                         // vừa (re)connect -> gửi đủ
}

// ------------------------------------------------------------- Serial: gõ lệnh như dashboard
// Ví dụ:  selectProgram {"program":"quick15"}   |   addDetergent   |   start   |   getState
void readSerial() {
  static char line[160]; static uint8_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (!n) continue;
      line[n] = 0; n = 0;
      if (configCommand(line)) continue;
      char *sp = strchr(line, ' ');
      JsonDocument params; if (sp) { *sp++ = 0; deserializeJson(params, sp); }
      JsonDocument resp; app.handleRpc(line, params.as<JsonVariantConst>(), resp);
      Serial.printf("[NÚT %s] %-40s -> %s | trạng thái: %s\n", app.cmd_time, app.cmd_vi,
                    app.cmd_ok ? "✔ OK" : app.cmd_result, STATE_VI[machine.state]);
      publishNow = true;
    } else if (n < sizeof line - 1) line[n++] = c;
  }
}

// ------------------------------------------------------------- cấu hình WiFi / token qua Serial (lưu NVS)
void loadConfig() {
  prefs.begin("washer", false);              // đọc-ghi: lần đầu chưa có vùng nhớ cũng không báo lỗi
  snprintf(cfgSsid, sizeof cfgSsid, "%s", prefs.getString("ssid", WIFI_SSID).c_str());
  snprintf(cfgPass, sizeof cfgPass, "%s", prefs.getString("pass", WIFI_PASSWORD).c_str());
  snprintf(cfgToken, sizeof cfgToken, "%s", prefs.getString("token", ACCESS_TOKEN).c_str());
  prefs.end();
}

bool configCommand(char *line) {
  if (!strncmp(line, "wifi ", 5)) {
    char *bar = strchr(line + 5, '|');
    if (!bar) { Serial.println(F("Cú pháp: wifi TEN_WIFI|MAT_KHAU")); return true; }
    *bar = 0;
    prefs.begin("washer", false); prefs.putString("ssid", line + 5); prefs.putString("pass", bar + 1); prefs.end();
    Serial.printf("[CẤU HÌNH] Đã lưu WiFi \"%s\". Gõ 'restart' để áp dụng.\n", line + 5);
    return true;
  }
  if (!strncmp(line, "token ", 6)) {
    prefs.begin("washer", false); prefs.putString("token", line + 6); prefs.end();
    Serial.println(F("[CẤU HÌNH] Đã lưu Access Token. Gõ 'restart' để áp dụng."));
    return true;
  }
  if (!strcmp(line, "config")) {
    loadConfig();
    Serial.printf("[CẤU HÌNH] WiFi: %s | Token: %.4s...%s | CoreIoT: %s:%u | WiFi %s, MQTT %s\n", cfgSsid, cfgToken,
                  strlen(cfgToken) > 8 ? cfgToken + strlen(cfgToken) - 4 : "", COREIOT_HOST, COREIOT_PORT,
                  WiFi.status() == WL_CONNECTED ? "OK" : "chưa", mqtt.connected() ? "OK" : "chưa");
    return true;
  }
  if (!strcmp(line, "restart")) { Serial.println(F("Khởi động lại...")); delay(200); ESP.restart(); }
  if (!strcmp(line, "help")) {
    Serial.println(F("Cấu hình: wifi TEN|MATKHAU  token XXX  config  restart"));
    Serial.println(F("Lệnh máy: selectProgram {\"program\":\"quick15\"}  addDetergent  start  pause  resume  stop  reset"));
    Serial.println(F("          setDryTemp {\"value\":60}  setIntensity {\"level\":3}  setTimer {\"minutes\":30}  getState"));
    return true;
  }
  return false;
}

// ------------------------------------------------------------- nút / cửa / đầu ra (tùy chọn)
void rpcLocal(const char *method, const char *paramsJson) {
  JsonDocument p; deserializeJson(p, paramsJson);
  JsonDocument resp; app.handleRpc(method, p.as<JsonVariantConst>(), resp);
  Serial.printf("[NÚT %s] %-40s -> %s | trạng thái: %s\n", app.cmd_time, app.cmd_vi,
                app.cmd_ok ? "✔ OK" : app.cmd_result, STATE_VI[machine.state]);
  publishNow = true;
}

#include "hw_io.h"     // đèn, nút, LCD của mạch này

void updateOutputs() {
  uint32_t now = millis();
  switch (machine.ledMode()) {                          // LED RGB = đèn trạng thái máy
    case 0: rgb(0, 40, 0); break;                                         // xanh sáng đứng
    case 1: if ((now / 500) % 2) rgb(0, 40, 0); else rgb(0, 0, 0); break;   // xanh nhấp nháy
    default: if ((now / 250) % 2) rgb(60, 0, 0); else rgb(0, 0, 0); break;  // đỏ nhấp nháy
  }
  // LED D13: sáng đứng = đã kết nối CoreIoT, nháy nhanh = đang kết nối
  digitalWrite(PIN_STATUS_LED, mqtt.connected() ? HIGH : ((now / 150) % 2));
  hwOutputs(now);
}

#ifdef WD_QEMU_TEST
#include "qemu_test.h"     // chỉ khi chạy thử trong QEMU; bản nạp cho Yolo UNO không dùng
#endif

// ------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200);
  pinMode(PIN_STATUS_LED, OUTPUT);
  hwBegin();
  delay(300);
  Serial.println(F("\n=== MÁY GIẶT SẤY - Yolo UNO + CoreIoT ==="));
  machine.begin();
  machine.seed(esp_random());
  machine.time_scale = DEFAULT_TIME_SCALE;
  loadConfig();
  Serial.println(F("Gõ 'help' để xem lệnh, 'config' để xem cấu hình."));
#ifndef WD_QEMU_TEST                           // QEMU không giả lập WiFi -> bỏ qua khi chạy thử
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfgSsid, cfgPass);
  Serial.printf("[WiFi] Đang kết nối %s ...\n", cfgSsid);
  configTime(0, 0, "pool.ntp.org", "time.google.com");     // giờ UTC; cộng TZ_OFFSET_S trong rtcLocal()
#endif
  mqtt.setServer(COREIOT_HOST, COREIOT_PORT);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(sizeof outBuf);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(3);                   // mặc định 15 s -> nút/LCD đứng lâu khi mất server
  net.setTimeout(3000);
  lastTick = millis();
}

void loop() {
  static bool wifiWasUp = false;
  bool wifiUp = WiFi.status() == WL_CONNECTED;
  if (wifiUp != wifiWasUp) {
    wifiWasUp = wifiUp;
    if (wifiUp) Serial.printf("[WiFi] Đã kết nối, IP %s\n", WiFi.localIP().toString().c_str());
    else Serial.println(F("[WiFi] Mất kết nối, đang thử lại..."));
  }
  mqttConnect();
  mqtt.loop();

  uint32_t now = millis();
  uint32_t real = now - lastTick;
  if (real >= 50) {
    if (real > 2000) real = 2000;               // treo/ngủ lâu -> không tua cả mẻ
    machine.tick(real / 1000.0f * machine.time_scale);
    lastTick = now;
  }

  readSerial();
  hwButtons();
  hwLcd();
  updateOutputs();
#ifdef WD_QEMU_TEST
  qemuTestStep();
#endif

  if (publishNow || (int32_t)(now - nextTelemetry) >= 0) {
    publishNow = false;
    nextTelemetry = now + TELEMETRY_MS;
    sendTelemetry(false);
    static uint32_t nextLog = 0;
    if ((int32_t)(now - nextLog) >= 0) {
      nextLog = now + 2000;
      uint16_t rem = (uint16_t)machine.remainingS();
      Serial.printf("%-11s %-20s nước=%5.1f%% Tn=%5.1fC Ts=%5.1fC ẩm=%5.1f%% %4.0frpm %4.0fW %5.1f%% còn %u:%02u %s\n",
                    STATE_VI[machine.state], machine.program_key != NO_PROGRAM ? PROGRAM_VI[machine.program_key] : "-",
                    machine.water_level, machine.water_temp, machine.drum_temp, machine.cloth_moisture,
                    machine.motor_rpm, machine.power_w, machine.progress(), rem / 60, rem % 60,
                    mqtt.connected() ? "" : "(chưa kết nối CoreIoT)");
    }
  }
}
