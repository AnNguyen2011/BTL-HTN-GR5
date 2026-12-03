// hw_io.h - đèn 3 màu, nút, LCD I2C cho mạch Yolo UNO. Được include trong main.cpp
// sau rpcLocal() và các biến machine / mqtt.
#pragma once
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ------------------------------------------------------------- đèn
static void setLight(uint8_t pinA, uint8_t pinB, uint8_t code) {
  digitalWrite(pinA, code & 1);
  digitalWrite(pinB, (code >> 1) & 1);
}

void hwOutputs(uint32_t now) {
  // Đèn #1: cơ cấu chấp hành (gần như không bao giờ bật cùng lúc)
  uint8_t c1 = 0;
  if (machine.inlet_valve) c1 = CODE_GREEN;
  else if (machine.pump) c1 = CODE_YELLOW;
  else if (machine.heater) c1 = CODE_RED;
  setLight(L1_PIN_A, L1_PIN_B, c1);

  // Đèn #2: trạng thái máy
  uint8_t st = machine.state, c2;
  if (st == FAULT) c2 = (now / 250) % 2 ? CODE_RED : 0;                 // đỏ nháy
  else if (st == DRYING || st == COOLING) c2 = CODE_YELLOW;             // đang sấy / làm nguội
  else if (machine.ledMode() == 1) c2 = (now / 500) % 2 ? CODE_GREEN : 0;  // đang chạy: xanh nháy
  else c2 = CODE_GREEN;                                                 // nghỉ / tạm dừng / xong
  setLight(L2_PIN_A, L2_PIN_B, c2);
}

// ------------------------------------------------------------- nút
// Mỗi mạch 2 nút: lệnh chạy khi THẢ hết nút của mạch đó. Nếu lúc giữ có lúc nhấn cả hai -> lệnh kết hợp.
//   Mạch #1: Mode | Start      | cả hai = Đã đổ xà phòng
//   Mạch #2: Stop | Reset      | cả hai = Giả lập lỗi quá nhiệt
// Chống dội 30 ms; nút chỉ có hiệu lực sau khi đã thấy ở trạng thái nhả (tránh lệnh giả lúc khởi động).
struct HwBtn { uint8_t pin; bool raw, stable, armed; uint32_t changed; };
static HwBtn hwBtn[4] = {{BTN_MODE}, {BTN_START}, {BTN_STOP}, {BTN_RESET}};
struct BtnGroup { bool active, combo, used[2]; };
static BtnGroup hwGroup[2];

static bool btnDown(uint8_t pin) { return digitalRead(pin) == (BTN_ACTIVE_LOW ? LOW : HIGH); }

// Trả về 0 = chưa có gì, 1 = nút thứ nhất, 2 = nút thứ hai, 3 = cả hai
static uint8_t groupUpdate(BtnGroup &g, const HwBtn &b1, const HwBtn &b2) {
  bool x = b1.stable && b1.armed, y = b2.stable && b2.armed;
  if (x || y) {
    if (!g.active) { g.active = true; g.combo = false; g.used[0] = g.used[1] = false; }
    if (x) g.used[0] = true;
    if (y) g.used[1] = true;
    if (x && y) g.combo = true;
    return 0;
  }
  if (!g.active) return 0;
  g.active = false;
  return g.combo ? 3 : (g.used[0] ? 1 : 2);
}

void hwButtons() {
  uint32_t now = millis();
  for (HwBtn &b : hwBtn) {
    bool d = btnDown(b.pin);
    if (d != b.raw) { b.raw = d; b.changed = now; }
    if (now - b.changed < 30) continue;              // chưa ổn định 30 ms
    if (!d) b.armed = true;                          // đã thấy nút nhả -> từ giờ mới nhận lệnh
    b.stable = d;
  }

  switch (groupUpdate(hwGroup[0], hwBtn[0], hwBtn[1])) {
    case 1: {                                        // Mode: chế độ kế tiếp
      char p[40];
      snprintf(p, sizeof p, "{\"program\":\"%s\"}", PROGRAM_KEY[(machine.selected + 1) % NUM_PROGRAMS]);
      rpcLocal("selectProgram", p);
      break;
    }
    case 2:                                          // Start: tạm dừng -> chạy tiếp; nghỉ -> bắt đầu; đang chạy -> bỏ qua
      if (machine.state == PAUSED) rpcLocal("resume", "{}");
      else if (isRunning(machine.state)) Serial.println(F("[NÚT] Start: máy đang chạy, bỏ qua"));
      else rpcLocal("start", "{}");
      break;
    case 3: rpcLocal("addDetergent", "{}"); break;
  }

  switch (groupUpdate(hwGroup[1], hwBtn[2], hwBtn[3])) {
    case 1: rpcLocal("pause", "{}"); break;          // Stop = tạm dừng, giữ nguyên mẻ
    case 2: rpcLocal(machine.state == FAULT ? "clearFault" : "reset", "{}"); break;
    case 3: rpcLocal("simulateFault", "{\"type\":\"overheat\"}"); break;
  }
}

// ------------------------------------------------------------- LCD (ASCII, không dấu)
static LiquidCrystal_I2C *hwLcdDev = nullptr;
static char lcdShown[2][17];
static const char *const LCD_STATE[NUM_STATES] = {"SAN SANG", "CAP NUOC", "GIAT", "XA NUOC", "GIU", "VAT KHO",
                                                  "SAY", "LAM NGUOI", "HOAN TAT", "TAM DUNG", "LOI", "HEN GIO"};
static const char *const LCD_PROG[NUM_PROGRAMS] = {"NHANH 15", "THUONG 45", "KY 90", "CHAN 120", "GIAT 30", "SAY 40"};
static const char *const LCD_FAULT[] = {"", "QUA NHIET", "KHONG CO NUOC", "NGHEN XA", "CUA MO"};
static const char *const LCD_INT[4] = {"VUA", "NHE", "VUA", "MANH"};

static void lcdPut(uint8_t row, const char *text) {
  char b[17];
  snprintf(b, sizeof b, "%-16s", text);
  if (!strcmp(b, lcdShown[row])) return;            // I2C chậm: chỉ ghi khi đổi
  strcpy(lcdShown[row], b);
  hwLcdDev->setCursor(0, row);
  hwLcdDev->print(b);
}

void hwBegin() {
  for (uint8_t p : {L1_PIN_A, L1_PIN_B, L2_PIN_A, L2_PIN_B}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  for (HwBtn &b : hwBtn) {
    pinMode(b.pin, BTN_ACTIVE_LOW ? INPUT_PULLUP : INPUT_PULLDOWN);
    b.raw = b.stable = false; b.armed = false; b.changed = 0;
  }
  Wire.begin(LCD_SDA, LCD_SCL);
  uint8_t addr = 0;
  for (uint8_t a = 0x20; a < 0x40 && !addr; a++) {   // PCF8574 / PCF8574A
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) addr = a;
  }
  if (!addr) { Serial.println(F("[LCD] Không thấy LCD trên I2C (cổng I2C4)")); return; }
  Serial.printf("[LCD] Địa chỉ 0x%02X\n", addr);
  hwLcdDev = new LiquidCrystal_I2C(addr, 16, 2);
  hwLcdDev->init();
  hwLcdDev->backlight();
  lcdPut(0, "SMART WASHER");
  lcdPut(1, "Yolo UNO+CoreIoT");
}

void hwLcd() {
  static uint32_t next = 0;
  static uint8_t page = 0;
  uint32_t now = millis();
  if (!hwLcdDev || (int32_t)(now - next) < 0) return;
  if (now < 2500) return;                           // giữ màn hình chào
  next = now + 1000;
  page = (page + 1) % 3;

  char l1[24], l2[24];
  uint8_t sp = machine.shownProgram(), st = machine.state;
  char net = mqtt.connected() ? '*' : ' ';          // '*' cuối dòng 1 = đã kết nối CoreIoT
  if (st == IDLE || st == DONE) snprintf(l1, sizeof l1, "%-10s%3up %c", LCD_PROG[sp], planMinutes(sp), net);
  else if (st == WAITING) snprintf(l1, sizeof l1, "HEN GIO %3u ph %c", machine.timerMinutesLeft(), net);
  else {
    uint16_t r = (uint16_t)machine.remainingS();
    snprintf(l1, sizeof l1, "%-9s%3u:%02u%c", LCD_STATE[st], r / 60, r % 60, net);
  }

  uint8_t alarm = machine.alarmBits();
  float dt = machine.dryTemp(sp);
  if (st == FAULT) snprintf(l2, sizeof l2, "LOI:%s", LCD_FAULT[machine.fault_code]);
  else if ((alarm & 4) && page == 0) snprintf(l2, sizeof l2, "CHUA DO XA PHONG");
  else if (st == DONE && page == 0) snprintf(l2, sizeof l2, "HOAN TAT - XONG!");
  else if ((alarm & 1) && page == 2) snprintf(l2, sizeof l2, "LECH TAI 600rpm");
  else if (page == 1 || !isActive(st)) {
    if (isnan(dt)) snprintf(l2, sizeof l2, "Say:-- %s", LCD_INT[machine.intensity]);
    else snprintf(l2, sizeof l2, "Say:%dC %s", (int)lroundf(dt), LCD_INT[machine.intensity]);
  } else if (page == 2)
    snprintf(l2, sizeof l2, "Nuoc%3d%% %4drpm", (int)lroundf(machine.water_level), (int)lroundf(machine.motor_rpm));
  else
    snprintf(l2, sizeof l2, "Tn%2dC Ts%2dC", (int)lroundf(machine.water_temp), (int)lroundf(machine.drum_temp));
  l1[16] = l2[16] = 0;
  lcdPut(0, l1);
  lcdPut(1, l2);
}
