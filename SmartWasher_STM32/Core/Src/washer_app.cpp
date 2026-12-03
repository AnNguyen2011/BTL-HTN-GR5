// TỰ SINH từ WasherDryer_Proteus.ino bằng sync_app.sh - sửa ở file .ino rồi chạy lại script.
#include "Arduino.h"
/*
 * =====================================================================
 *  MÁY GIẶT SẤY THÔNG MINH - Arduino Uno (ATmega328P 16 MHz) cho Proteus 8   v1.4
 * ---------------------------------------------------------------------
 *  Dùng chung lõi FSM washer_core.h với firmware Yolo UNO và bản Python.
 *
 *  SƠ ĐỒ CHÂN (giữ nguyên từ v1.3 - mạch cũ không phải đổi chân)
 *    D0/D1  Serial 9600 -> Virtual Terminal / COMPIM (cầu nối CoreIoT)
 *    D2 LED van nước  D3 LED bơm xả  D4 LED điện trở  D5 LED quạt  D6 PWM động cơ (L293D EN1)
 *    D7..D12 LCD 16x2 (D7=DB7 D8=DB6 D9=DB5 D10=DB4 D11=E D12=RS)   D13 LED xanh (trạng thái)
 *    A0 5 nút (thang điện trở, R1 10k kéo lên +5V)   A1 công tắc cửa (đóng = GND)
 *    A2 còi   A3 LED đỏ (lỗi)   A4 LM35   A5 không dùng để thay đổi tốc độ mô phỏng
 *  BẮT BUỘC TRONG PROTEUS: AVCC nối +5V; U1: CKSEL=(1111) Ext. Crystal 8.0-MHz, CLKDIV8=(1) Unprogrammed, 16MHz.
 *
 *  LUỒNG MỖI VÒNG LẶP:  (1) đọc nút + cửa (10 ms)  (2) đọc lệnh Serial  (3) mô phỏng FSM
 *                       (4) xuất LED/động cơ/còi  (5) LCD (1 s)  (6) gửi báo cáo T:/E: (1 s)
 *  TỰ KIỂM TRA LÚC BẬT: xung nhịp (so với dao động watchdog 128 kHz), ADC/AVCC, đường nút A0/R1/+5V.
 *
 *  Lệnh Serial (Enter để gửi): select 0-5 | start [0-5] | pause | resume | stop | reset | detergent
 *    open | close | clear | intensity 1-3 | drytemp 40-80 | drydelta n | timer phut | cancel
 *    fault 0/1/2/4/8/16 | get | diag | help
 * =====================================================================
 */
#include <LiquidCrystal.h>        // bản STM32: LiquidCrystal.h trong thư mục stm32 (driver HD44780 nhỏ)
#include "washer_core.h"

// ---- Khác nhau giữa ATmega328P (5 V) và STM32F103 (3,3 V). File này dùng chung cho cả hai.
#if defined(__AVR__)
  #define VREF_MV     5000                      // AVCC
  #define T_NOI_REF   "NOI AVCC -> +5V"
  #define T_ADC_LOI   "LOI ADC:NOI AVCC"
  #define T_R1        "KT R1 +5V"
  #define S_NGUON     "+5V"
#else
  #include "board_stm32.h"                    // VREF_MV = 3300, adcHw(), chữ cảnh báo cho VDDA/+3.3V
#endif

using namespace wd;

// ------------------------------------------------------------- chân
// Đồng bộ mặc định với Core IoT Python: 1 giây thực = 20 giây mô phỏng.
const float SIMULATION_TIME_SCALE = 20.0f;
const uint32_t UI_UPDATE_INTERVAL_MS = 1000UL;
const uint32_t VT_SUMMARY_INTERVAL_MS = 30000UL;
const uint8_t PIN_VALVE = 2, PIN_PUMP = 3, PIN_HEATER = 4, PIN_FAN = 5, PIN_MOTOR = 6;
const uint8_t PIN_LED_GREEN = 13, PIN_LED_RED = A3, PIN_BUZZER = A2, PIN_DOOR = A1;
const uint8_t ADC_BUTTONS = 0, ADC_LM35 = 4;                         // kênh ADC (A0, A4); tốc độ mô phỏng cố định

LiquidCrystal lcd(12, 11, 10, 9, 8, 7);
WasherDryer m;
uint32_t bridge_epoch, bridge_epoch_tick;
uint32_t bridgeClock() {
  return bridge_epoch ? bridge_epoch + (millis() - bridge_epoch_tick) / 1000UL : 0;
}

// ------------------------------------------------------------- chữ ASCII cho LCD (trong flash)
const char S0[] PROGMEM = "SAN SANG";  const char S1[] PROGMEM = "CAP NUOC";  const char S2[] PROGMEM = "GIAT";
const char S3[] PROGMEM = "XA NUOC";   const char S4[] PROGMEM = "GIU";       const char S5[] PROGMEM = "VAT KHO";
const char S6[] PROGMEM = "SAY";       const char S7[] PROGMEM = "LAM NGUOI"; const char S8[] PROGMEM = "HOAN TAT";
const char S9[] PROGMEM = "TAM DUNG";  const char S10[] PROGMEM = "LOI";      const char S11[] PROGMEM = "HEN GIO";
const char *const STATE_TXT[] PROGMEM = {S0, S1, S2, S3, S4, S5, S6, S7, S8, S9, S10, S11};
const char P0[] PROGMEM = "NHANH 15";  const char P1[] PROGMEM = "THUONG 45"; const char P2[] PROGMEM = "KY 90";
const char P3[] PROGMEM = "CHAN 120";  const char P4[] PROGMEM = "GIAT 30";   const char P5[] PROGMEM = "SAY 40";
const char *const PROG_TXT[] PROGMEM = {P0, P1, P2, P3, P4, P5};
const char F1[] PROGMEM = "QUA NHIET"; const char F2[] PROGMEM = "KHONG CO NUOC";
const char F3[] PROGMEM = "NGHEN XA";  const char F4[] PROGMEM = "CUA MO";
const char *const FAULT_TXT[] PROGMEM = {S0, F1, F2, F3, F4};
const char I1[] PROGMEM = "NHE"; const char I2[] PROGMEM = "VUA"; const char I3[] PROGMEM = "MANH";
const char *const INT_TXT[] PROGMEM = {I2, I1, I2, I3};
// Tên lệnh Serial theo đúng thứ tự enum Method (M_SELECT .. M_GET_STATE)
const char M0[] PROGMEM = "select";  const char M1[] PROGMEM = "detergent"; const char M2[] PROGMEM = "drytemp";
const char M3[] PROGMEM = "start";   const char M4[] PROGMEM = "pause";     const char M5[] PROGMEM = "resume";
const char M6[] PROGMEM = "stop";    const char M7[] PROGMEM = "reset";     const char M8[] PROGMEM = "open";
const char M9[] PROGMEM = "close";   const char M10[] PROGMEM = "clear";    const char M11[] PROGMEM = "intensity";
const char M12[] PROGMEM = "timer";  const char M13[] PROGMEM = "cancel";   const char M14[] PROGMEM = "fault";
const char M15[] PROGMEM = "get";
const char *const METHOD_TXT[] PROGMEM = {M0, M1, M2, M3, M4, M5, M6, M7, M8, M9, M10, M11, M12, M13, M14, M15};
enum LocalCmd : uint8_t {
  C_DRYDELTA = 100, C_HELP, C_DIAG, C_IOT,
  C_CFG_WASH, C_CFG_DRY, C_CFG_SPIN, C_CFG_SCALE, C_CLOCK, C_TIMER_EPOCH
};

// ------------------------------------------------------------- ghép chuỗi gọn (thay snprintf, tiết kiệm ~1,2 KB flash)
struct Line {
  char s[17]; uint8_t n;
  Line() : n(0) { s[0] = 0; }
  Line &P(const char *p) { while (n < 16 && pgm_read_byte(p)) s[n++] = pgm_read_byte(p++); s[n] = 0; return *this; }
  Line &T(const char *const *tbl, uint8_t i) { return P((const char *)pgm_read_word(&tbl[i])); }
  Line &C(char c) { if (n < 16) s[n++] = c; s[n] = 0; return *this; }
  Line &U(uint16_t v, uint8_t width = 0, char pad = ' ') {
    char d[6]; uint8_t k = 0;
    do { d[k++] = '0' + v % 10; v /= 10; } while (v);
    while (width > k) { C(pad); width--; }
    while (k) C(d[--k]);
    return *this;
  }
  Line &Fill(uint8_t col) { while (n < col) C(' '); return *this; }
};

// ------------------------------------------------------------- trạng thái giao diện
uint32_t last_tick_ms, next_scan, next_report, next_lcd, beep_until;
uint8_t lcd_page, btn_last = 0xFF, btn_stable, door_last = 2;
bool btn_armed;              // nút chỉ có hiệu lực sau khi đã thấy "không nhấn" (A0 ≈ 5 V)
bool iot_mode;               // false: Virtual Terminal hiện chữ dễ đọc; true: dòng T:/E:/R: cho cầu nối CoreIoT
bool serial_command;          // chỉ trả R: cho RPC đi từ UART, không cho nút vật lý chiếm phản hồi
bool vt_summary = true;      // in bảng cài đặt ở lần báo cáo kế tiếp
// Lịch báo cáo dùng millis(): trạng thái 1 s, bảng cài đặt 30 s.
bool vt_force;               // in dòng trạng thái ngay (sau lệnh / sự kiện)
bool adc_fault;              // ADC không chuyển đổi được (thường do AVCC không có nguồn)
char rx[24]; uint8_t rx_len;

void beep(uint16_t ms) { beep_until = millis() + ms; }

// ------------------------------------------------------------- ADC an toàn (có thời gian chờ tối đa)
// Không dùng analogRead(): nếu AVCC hở, Proteus báo "Reference value = 0" và analogRead() có thể kẹt mãi.
int16_t adcRead(uint8_t ch) {               // trả về 0..1023 (10 bit) hoặc -1 nếu ADC không chạy
#if defined(__AVR__)
  ADMUX = _BV(REFS0) | (ch & 7);              // tham chiếu = AVCC
  ADCSRA = _BV(ADEN) | _BV(ADSC) | 7;         // bật ADC, chia xung 128 -> 125 kHz
  for (uint16_t i = 0; i < 4000; i++)         // 1 lần đo ~ 1700 chu kỳ; chờ tối đa ~ 2 ms
    if (!(ADCSRA & _BV(ADSC))) { adc_fault = false; return ADC; }
  adc_fault = true;
  return -1;
#else
  int16_t v = adcHw(ch);                      // STM32: ADC 12 bit -> 10 bit, có thời gian chờ
  adc_fault = v < 0;
  return v;
#endif
}

// ------------------------------------------------------------- Serial: báo cáo cho cầu nối CoreIoT
void printField(int32_t v) { Serial.print(v); Serial.print(','); }
void printX(float x, float k) { printField((int32_t)lroundf(x * k)); }

// ---- Virtual Terminal: trạng thái mỗi 1 s; bảng cài đặt mỗi 30 s hoặc khi đổi cài đặt
void printP(const char *p) { Serial.print((const __FlashStringHelper *)p); }
void printT(const char *const *tbl, uint8_t i) { printP((const char *)pgm_read_word(&tbl[i])); }
void print1(float v) { int16_t x = (int16_t)lroundf(v * 10); Serial.print(x / 10); Serial.print('.'); Serial.print(abs(x % 10)); }
void vtSummary() {
  uint8_t sp = m.shownProgram();
  float dry = m.dryTemp(sp);
  printP(PSTR("===== Che do: ")); printT(PROG_TXT, sp);
  printP(PSTR(" | Cuong do: ")); printT(INT_TXT, m.intensity);
  printP(PSTR(" | Say: ")); if (isnan(dry)) printP(PSTR("khong")); else { Serial.print((int)lroundf(dry)); Serial.print('C'); }
  printP(PSTR(" | Xa phong: ")); printP(m.detergent ? PSTR("da do") : PSTR("chua"));
  printP(PSTR(" | Cua: ")); printP(m.door_open ? PSTR("mo") : PSTR("dong"));
  printP(PSTR(" | Moi truong: ")); print1(m.ambient); printP(PSTR("C | Ti le: 1s thuc = 60s mo phong =====")); Serial.println();
}
void vtReport() {
  static uint32_t lastStatusMs = 0;
  static uint32_t lastSummaryMs = 0;

  uint32_t now = millis();
  bool summaryDue = vt_summary || (now - lastSummaryMs >= VT_SUMMARY_INTERVAL_MS);
  bool statusDue = vt_force || (now - lastStatusMs >= UI_UPDATE_INTERVAL_MS);

  if (summaryDue) {
    vt_summary = false;
    lastSummaryMs = now;
    vtSummary();
    statusDue = true;
  }

  if (!statusDue) return;

  vt_force = false;
  lastStatusMs = now;

  uint8_t st = m.state;
  printT(STATE_TXT, st);

  if (isActive(st) || st == PAUSED) {
    uint16_t r = (uint16_t)m.remainingS();
    printP(PSTR(" | Con "));
    Serial.print(r / 60);
    Serial.print(':');
    if (r % 60 < 10) Serial.print('0');
    Serial.print(r % 60);
  }

  printP(PSTR(" | Nuoc "));
  Serial.print((int)lroundf(m.water_level));
  printP(PSTR("% "));
  print1(m.water_temp);

  printP(PSTR("C | Long "));
  print1(m.drum_temp);

  printP(PSTR("C | Dong co "));
  Serial.print((int)lroundf(m.motor_rpm));

  printP(PSTR(" rpm | Loi: "));
  if (m.fault_code) printT(FAULT_TXT, m.fault_code);
  else printP(PSTR("khong"));

  Serial.println();
}

// T: thứ tự cố định, xem T_FIELDS trong bridge_proteus.py
void report() {
  if (!iot_mode) { vtReport(); return; }               // Virtual Terminal: chữ dễ đọc
  uint8_t sp = m.shownProgram();
  float dry = m.dryTemp(sp);
  Serial.print(F("T:"));
  printField(m.state); printField(m.paused_from); printField(m.program_key == NO_PROGRAM ? -1 : m.program_key);
  printField(m.selected); printField(m.step_idx); printField(m.intensity);
  printX(m.water_level, 10); printX(m.water_temp, 10); printX(m.drum_temp, 10); printX(m.humidity, 10);
  printX(m.cloth_moisture, 10); printX(m.motor_rpm, 1); printX(m.vibration, 100); printX(m.power_w, 1);
  printX(m.energy_kwh, 1000); printX(m.water_used_l, 10); printX(m.progress(), 10); printX(m.remainingS(), 1);
  printField(m.fault_code); printField(m.alarmBits()); printField(m.detergentStatus()); printField(m.phaseCode());
  printField(m.ledMode());
  printField((m.heater ? 1 : 0) | (m.fan ? 2 : 0) | (m.pump ? 4 : 0) | (m.inlet_valve ? 8 : 0) | (m.door_open ? 16 : 0) |
             (m.door_locked ? 32 : 0) | (m.detergent ? 64 : 0) | (m.recovering ? 128 : 0));
  printField(isnan(dry) ? 0 : (int32_t)lroundf(dry * 10)); printField(isnan(m.user_dry_temp) ? 0 : 1);
  printX(m.load_kg, 10); printField(m.timerMinutesLeft()); printField(m.cmd_count); printField(m.last_cmd);
  printField(m.last_err); printX(m.ambient, 10);
  printField((int32_t)lroundf(m.time_scale)); printField(m.last_arg);
  Serial.println(isnan(m.washTemp(sp)) ? 0 : (int32_t)lroundf(m.washTemp(sp) * 10));
}

// E:<mã>,<a>,<b> - sự kiện (cầu nối dịch sang tiếng Việt)
// Sự kiện dạng chữ cho Virtual Terminal
void printEvent(const Event &e) {
  if (e.code <= EV_INTENSITY || e.code == EV_RESET) vt_summary = true;   // đổi chế độ/cài đặt -> in lại bảng
  if (e.code != EV_CMD && e.code != EV_TIMER_AT) { printP(PSTR(">> ")); vt_force = true; }
  switch (e.code) {
    case EV_SELECT:           printP(PSTR("Doi che do: ")); printT(PROG_TXT, e.a); break;
    case EV_REMIND_DETERGENT: printP(PSTR("Nhac: chua do xa phong")); break;
    case EV_DRY_SET:          printP(PSTR("Nhiet say: ")); Serial.print(e.a); Serial.print('C'); break;
    case EV_DETERGENT:        printP(PSTR("Da do xa phong")); break;
    case EV_START:            printP(PSTR("Bat dau ")); printT(PROG_TXT, e.a); break;
    case EV_TIMER_MIN:        printP(PSTR("Hen gio sau ")); Serial.print(e.b); printP(PSTR(" phut")); break;
    case EV_TIMER_CANCEL:     printP(PSTR("Huy hen gio")); break;
    case EV_TIMER_FAIL:       printP(PSTR("Hen gio khong chay duoc")); break;
    case EV_INTENSITY:        printP(PSTR("Cuong do: ")); printT(INT_TXT, e.a); break;
    case EV_PAUSE:            printP(PSTR("Tam dung")); break;
    case EV_RESUME:           printP(PSTR("Tiep tuc")); break;
    case EV_STOP:             printP(PSTR("Dung")); break;
    case EV_RESET:            printP(PSTR("RESET: huy me, xa nuoc va lam nguoi an toan")); break;
    case EV_CLEAR_FAULT:      printP(PSTR("Da xoa loi")); break;
    case EV_SIM_FAULT:                                 // a = bit: 1 qua nhiet, 2 khong co nuoc, 4 nghet xa, 8 lech tai, 16 cua mo
      printP(PSTR("Gia lap: "));
      printP(e.a == INJ_OVERHEAT ? PSTR("qua nhiet") : e.a == INJ_NO_WATER ? PSTR("khong co nuoc") :
             e.a == INJ_DRAIN_BLOCKED ? PSTR("nghet xa") : e.a == INJ_UNBALANCE ? PSTR("lech tai") : PSTR("cua mo"));
      break;
    case EV_SIM_OFF:          printP(PSTR("Tat gia lap loi")); break;
    case EV_DONE:             printP(PSTR("*** HOAN TAT ***")); break;
    case EV_FAULT:            printP(PSTR("!!! LOI: ")); printT(FAULT_TXT, e.a); break;
    case EV_UNBALANCE:        printP(PSTR("Lech tai: vat 600rpm")); break;
    default: return;                                   // EV_CMD, EV_TIMER_AT: không in
  }
  Serial.println();
}

void flushEvents() {
  Event e;
  while (m.popEvent(e)) {
    if (iot_mode) { Serial.print(F("E:")); Serial.print(e.code); Serial.print(','); Serial.print(e.a); Serial.print(','); Serial.println(e.b); }
    else printEvent(e);
    if (e.code == EV_DONE) beep(600);
    if (e.code == EV_FAULT) beep(300);
  }
}

// ------------------------------------------------------------- chẩn đoán nguồn / dây
void diag() {
  int16_t a0 = adcRead(ADC_BUTTONS), a4 = adcRead(ADC_LM35);
  Serial.print(F("Kiem tra: ADC=")); Serial.print(adc_fault ? F("LOI(" T_NOI_REF ")") : F("OK"));
  Serial.print(F(" A0=")); Serial.print(a0 < 0 ? -1 : a0 * (long)VREF_MV / 1023); Serial.print(F("mV"));
  Serial.print(a0 > 700 ? F("[OK]") : a0 >= 0 && a0 < 46 ? F("[0V: R1/" S_NGUON "?]") : F("[dang nhan]"));
  Serial.print(F(" LM35=")); Serial.print(a4 < 0 ? -1 : a4 * (long)(VREF_MV / 10) / 1023); Serial.print(F("C"));
  Serial.print(F(" Toc do mo phong=")); Serial.print((int)lroundf(m.time_scale)); Serial.print(F("x"));
  Serial.print(F(" cua=")); Serial.print(digitalRead(PIN_DOOR) == LOW ? F("DONG") : F("MO"));
  Serial.print(F(" nut=")); Serial.println(btn_armed ? F("san_sang") : F("CHUA(A0 chua len " S_NGUON ")"));
}

// ------------------------------------------------------------- lệnh (từ Serial hoặc nút)
uint8_t methodId(const char *s) {
  for (uint8_t i = 0; i < M_UNKNOWN; i++) if (!strcmp_P(s, (const char *)pgm_read_word(&METHOD_TXT[i]))) return i;
  if (!strcmp_P(s, PSTR("drydelta"))) return C_DRYDELTA;
  if (!strcmp_P(s, PSTR("help"))) return C_HELP;
  if (!strcmp_P(s, PSTR("diag"))) return C_DIAG;
  if (!strcmp_P(s, PSTR("iot"))) return C_IOT;
  if (!strcmp_P(s, PSTR("cfgwash"))) return C_CFG_WASH;
  if (!strcmp_P(s, PSTR("cfgdry"))) return C_CFG_DRY;
  if (!strcmp_P(s, PSTR("cfgspin"))) return C_CFG_SPIN;
  if (!strcmp_P(s, PSTR("cfgscale"))) return C_CFG_SCALE;
  if (!strcmp_P(s, PSTR("clock"))) return C_CLOCK;
  if (!strcmp_P(s, PSTR("timerat"))) return C_TIMER_EPOCH;
  return M_UNKNOWN;
}

// Parse the decimal command values without pulling newlib's large strtod implementation.
float parseDecimal(const char *s) {
  bool negative = false;
  uint32_t whole = 0, fraction = 0, scale = 1;
  if (*s == '-' || *s == '+') negative = (*s++ == '-');
  while (*s >= '0' && *s <= '9') {
    if (whole < 1000000UL) whole = whole * 10UL + (uint8_t)(*s - '0');
    ++s;
  }
  if (*s == '.') {
    ++s;
    for (uint8_t digits = 0; digits < 6 && *s >= '0' && *s <= '9'; ++digits, ++s) {
      fraction = fraction * 10UL + (uint8_t)(*s - '0');
      scale *= 10UL;
    }
  }
  float value = (float)whole + (scale > 1 ? (float)fraction / (float)scale : 0.0f);
  return negative ? -value : value;
}

void runCommand(uint8_t id, const char *arg) {
  bool has = arg && *arg;
  int16_t a = has ? atoi(arg) : 0;
  uint8_t err = OK, mid = id;
  switch (id) {
    case M_SELECT:       err = has ? m.selectProgram(a) : (uint8_t)E_BAD_PROGRAM; break;
    case M_DETERGENT:    err = m.addDetergent(); break;
    case M_DRYTEMP:      err = has ? m.setDryTemp(parseDecimal(arg), NAN) : (uint8_t)E_BAD_VALUE; break;
    case C_DRYDELTA:     mid = M_DRYTEMP; err = has ? m.setDryTemp(NAN, parseDecimal(arg)) : (uint8_t)E_BAD_VALUE; break;
    case M_START:        err = m.start(has ? (uint8_t)a : (uint8_t)NO_PROGRAM); break;
    case M_PAUSE:        err = m.pause(); break;
    case M_RESUME:       err = m.resume(); break;
    case M_STOP:         err = m.stop(); break;           // dừng và xả/làm nguội an toàn như Core IoT sim
    case M_RESET:        err = m.reset(); break;
    case M_OPEN_DOOR:    err = m.openDoor(); break;
    case M_CLOSE_DOOR:   err = m.closeDoor(); break;
    case M_CLEAR_FAULT:  err = m.clearFault(); break;
    case M_INTENSITY:    err = m.setIntensity(a); break;
    case M_TIMER: {
      uint8_t p = NO_PROGRAM;
      const char *second = has ? strchr(arg, ' ') : 0;
      if (second) {
        int16_t parsed = atoi(second + 1);
        if (parsed >= 0 && parsed < NUM_PROGRAMS) p = (uint8_t)parsed;
        else { err = E_BAD_PROGRAM; break; }
      }
      err = has ? m.setTimerMinutes(parseDecimal(arg), p) : (uint8_t)E_BAD_VALUE;
      break;
    }
    case C_TIMER_EPOCH: {
      if (!has) { err = E_BAD_VALUE; break; }
      uint32_t epoch = (uint32_t)strtoul(arg, 0, 10);
      const char *second = strchr(arg, ' ');
      int16_t p = second ? atoi(second + 1) : -1;
      if (p < -1 || p >= NUM_PROGRAMS) { err = E_BAD_PROGRAM; break; }
      a = p; mid = M_TIMER;
      err = m.setTimerEpoch(epoch, p < 0 ? NO_PROGRAM : (uint8_t)p);
      break;
    }
    case M_CANCEL_TIMER: err = m.cancelTimer(); break;
    case M_SIM_FAULT:    err = m.simulateFault((uint8_t)a); break;
    case M_GET_STATE:    vt_summary = true; break;        // Virtual Terminal: in lại bảng cài đặt
    case C_DIAG:         diag(); return;
    case C_IOT:          iot_mode = !has || a != 0; return;   // cầu nối gửi "iot" khi kết nối
    case C_CFG_WASH:     if (has) m.setWashTempCfg(parseDecimal(arg)); else err = E_BAD_VALUE; if (!err) { report(); return; } break;
    case C_CFG_DRY:      if (has) m.setDryTempCfg(parseDecimal(arg)); else err = E_BAD_VALUE; if (!err) { report(); return; } break;
    case C_CFG_SPIN:     if (has) m.setSpinCfg(parseDecimal(arg)); else err = E_BAD_VALUE; if (!err) { report(); return; } break;
    case C_CFG_SCALE:    if (has) m.setTimeScale(parseDecimal(arg)); else err = E_BAD_VALUE; if (!err) { report(); return; } break;
    case C_CLOCK:
      if (has) { bridge_epoch = (uint32_t)strtoul(arg, 0, 10); bridge_epoch_tick = millis(); }
      return;
    case C_HELP:
      Serial.println(F("Lenh: select 0-5|start|pause|resume|stop|reset|detergent|open|close|clear|"
                       "intensity 1-3|drytemp 40-80|drydelta n|timer phut|cancel|fault 0/1/2/4/8/16|get|diag"));
      return;
    default:             mid = M_UNKNOWN; err = E_UNKNOWN_METHOD; break;
  }
  // Không tăng thời gian mô phỏng khi nhận lệnh; loop() là nơi duy nhất gọi m.tick().
  m.logCmd(mid, err, a);
  if (iot_mode && serial_command) { Serial.print(F("R:")); Serial.print(mid); Serial.print(','); Serial.println(err); }
  else if (err) {
    printP(PSTR(">> Tu choi: "));
    switch (err) {
      case E_BUSY: case E_SELECT_BUSY: case E_DETERGENT_RUNNING: case E_INTENSITY_RUNNING: case E_TIMER_BUSY:
                              printP(PSTR("may dang chay")); break;
      case E_DOOR_OPEN: case E_RESUME_DOOR: case E_RESET_DOOR: case E_CLEAR_DOOR: printP(PSTR("cua dang mo")); break;
      case E_NO_DETERGENT:    printP(PSTR("chua do xa phong")); break;
      case E_STOP_FAULT:      printP(PSTR("dang loi, bam RESET")); break;
      case E_NOT_PAUSED:      printP(mid == M_RESET ? PSTR("chi RESET duoc sau khi bam STOP") : PSTR("khong co qua trinh dang dung")); break;
      case E_PAUSE_STATE:     printP(PSTR("khong co qua trinh dang chay")); break;
      case E_DOOR_LOCKED:     printP(PSTR("cua dang khoa")); break;
      case E_NO_FAULT:        printP(PSTR("khong co loi")); break;
      case E_BAD_FAULT:       printP(PSTR("fault chi nhan 0, 1, 2, 4, 8, 16 (go help)")); break;
      case E_UNKNOWN_METHOD:  printP(PSTR("lenh khong ton tai, go help")); break;
      default:                printP(PSTR("gia tri/trang thai khong hop le (ma ")); Serial.print(err); Serial.print(')');
    }
    Serial.println();
  }
  beep(err ? 150 : 40);

  vt_force = true;
  flushEvents();
  report();
  next_report = millis() + UI_UPDATE_INTERVAL_MS;
  next_lcd = 0;                                        // vẽ lại LCD ngay
}

// ------------------------------------------------------------- (1) đầu vào: nút + cửa
// Thang điện trở: R1 10k kéo A0 lên +5V; nút nối A0 xuống GND qua 0 / 1k / 2.2k / 4.7k / 10k
uint8_t decodeButton(int16_t v) {
  if (v < 0) return 0xFE;    // ADC lỗi
  if (v < 46) return 0;      // MODE  (0 V)
  if (v < 138) return 1;     // START (0,45 V)
  if (v < 255) return 2;     // STOP  (0,90 V)
  if (v < 420) return 3;     // RESET (1,60 V)
  if (v < 700) return 4;     // SOAP  (2,50 V)
  return 0xFF;               // không nhấn (5 V)
}

void onButton(uint8_t b) {
  char a[4];
  switch (b) {
    case 0: itoa((m.selected + 1) % NUM_PROGRAMS, a, 10); runCommand(M_SELECT, a); break;
    case 1: runCommand(M_START, 0); break;                 // START: chạy mới, hoặc chạy tiếp sau STOP
    case 2: runCommand(M_STOP, 0); break;
    case 3: runCommand(M_RESET, 0); break;
    case 4: runCommand(M_DETERGENT, 0); break;
  }
}

void scanDoor() {   // đóng = LOW. Mở cửa khi đang khóa = phá khóa -> lỗi DOOR_OPEN
  uint8_t closed = digitalRead(PIN_DOOR) == LOW;
  if (closed == door_last) return;
  door_last = closed;
  if (closed) runCommand(M_CLOSE_DOOR, 0);
  else if (m.door_locked) { m.simulateFault(INJ_DOOR); flushEvents(); report(); }
  else runCommand(M_OPEN_DOOR, 0);
}

/*void scanButtons() {
  uint8_t b = decodeButton(adcRead(ADC_BUTTONS));
  if (b == 0xFF) btn_armed = true;
  if (!btn_armed || b == 0xFE) return;                  // chưa thấy A0 = 5 V lần nào, hoặc ADC lỗi
  if (b == btn_last) {
    if (btn_stable < 3 && ++btn_stable == 3 && b != 0xFF) onButton(b);   // ổn định 30 ms mới nhận
  } else { btn_last = b; btn_stable = 0; }
}*/

void scanButtons() {
  static uint8_t lastDebug = 0xFF;

  int16_t adc = adcRead(ADC_BUTTONS);
  uint8_t b = decodeButton(adc);

  if (b == 0xFF) btn_armed = true;

  if (!iot_mode && b != lastDebug) {
    lastDebug = b;

    Serial.print(F("ADC PA0 = "));
    Serial.print(adc);
    Serial.print(F(" | Button = "));
    Serial.print(b);
    Serial.print(F(" | Armed = "));
    Serial.println(btn_armed ? 1 : 0);
  }

  if (!btn_armed || b == 0xFE) return;

  if (b == btn_last) {
    if (btn_stable < 3 && ++btn_stable == 3 && b != 0xFF) {
      if (!iot_mode) {
        Serial.print(F("BUTTON ACCEPTED = "));
        Serial.println(b);
      }
      onButton(b);
    }
  } else {
    btn_last = b;
    btn_stable = 0;
  }
}

// ------------------------------------------------------------- (2) đầu vào: lệnh Serial
void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (!rx_len) continue;
      rx[rx_len] = 0; rx_len = 0;
      char *arg = strchr(rx, ' ');
      if (arg) { *arg++ = 0; while (*arg == ' ') arg++; }
      serial_command = true;
      runCommand(methodId(rx), arg);
      serial_command = false;
    } else if (rx_len < sizeof(rx) - 1) rx[rx_len++] = c;
  }
}

// ------------------------------------------------------------- (4) đầu ra: LED, động cơ, còi
void updateOutputs(uint32_t now) {
  digitalWrite(PIN_VALVE, m.inlet_valve);
  digitalWrite(PIN_PUMP, m.pump);
  digitalWrite(PIN_HEATER, m.heater);
  digitalWrite(PIN_FAN, m.fan);
  // PWM tối thiểu 63%: MOTOR-DC của Proteus có tải (LOAD) 50% nên cần > 50% điện áp mới khởi động được
  analogWrite(PIN_MOTOR, m.motor_rpm > 0 ? (uint8_t)(160 + (m.motor_rpm > 1400 ? 1400 : m.motor_rpm) * 95 / 1400) : 0);
  uint8_t led = m.ledMode();   // 0 xanh đứng, 1 xanh nháy, 2 đỏ nháy
  digitalWrite(PIN_LED_GREEN, led == 0 || (led == 1 && (now / 500) % 2));
  digitalWrite(PIN_LED_RED, led == 2 && (now / 250) % 2);
  digitalWrite(PIN_BUZZER, now < beep_until || (m.state == FAULT && (now / 250) % 8 == 0));
}

// ------------------------------------------------------------- (5) LCD
void lcdShow(const Line &l1, const Line &l2) {
  Line a = l1, b = l2; a.Fill(16); b.Fill(16);
  lcd.setCursor(0, 0); lcd.print(a.s);
  lcd.setCursor(0, 1); lcd.print(b.s);
}

// Cảnh báo phần cứng (ưu tiên hiện trên LCD), 0 = không có
uint8_t hardwareWarning() {
  if (adc_fault) return 2;
  if (!btn_armed && millis() > 3000) return 3;
  return 0;
}

void updateLcd() {
  Line l1, l2;
  uint8_t sp = m.shownProgram(), st = m.state;
  if (st == IDLE || st == DONE) l1.T(PROG_TXT, sp).C(' ').U(planMinutes(sp)).C('p');
  else if (st == WAITING) l1.P(PSTR("HEN GIO ")).U(m.timerMinutesLeft()).P(PSTR(" phut"));
  else {
    uint16_t r = (uint16_t)m.remainingS();
    if (st == PAUSED) l1.P(PSTR("TAM DUNG")); else l1.T(STATE_TXT, st);
    l1.Fill(10).U(r / 60, 3).C(':').U(r % 60, 2, '0');
  }

  uint8_t alarm = m.alarmBits(), hw = hardwareWarning();
  lcd_page = (lcd_page + 1) % 3;
  if (hw && lcd_page != 1) {
    if (hw == 2) l2.P(PSTR(T_ADC_LOI));
    else l2.P(PSTR("NUT:" T_R1));
  } else if (st == FAULT) l2.P(PSTR("LOI:")).T(FAULT_TXT, m.fault_code);
  else if ((alarm & 4) && lcd_page == 0) l2.P(PSTR("CHUA DO XA PHONG"));
  else if (st == DONE && lcd_page == 0) l2.P(PSTR("HOAN TAT - XONG!"));
  else if ((alarm & 1) && lcd_page == 2) l2.P(PSTR("LECH TAI 600rpm"));
  else if (lcd_page == 1 || !isActive(st)) {
    float dt = m.dryTemp(sp);
    l2.P(PSTR("Say:"));
    if (isnan(dt)) l2.P(PSTR("--")); else l2.U((uint16_t)lroundf(dt)).C('C');
    l2.C(' ').T(INT_TXT, m.intensity);
  } else if (lcd_page == 2) l2.C('N').U((uint16_t)lroundf(m.water_level), 2).P(PSTR("% ")).U((uint16_t)lroundf(m.motor_rpm), 4).P(PSTR("rpm"));
  else l2.P(PSTR("Tn")).U((uint16_t)lroundf(m.water_temp), 2).P(PSTR("C Ts")).U((uint16_t)lroundf(m.drum_temp), 2).C('C');
  lcdShow(l1, l2);
}

// ------------------------------------------------------------- cảm biến (1 s/lần)
void readSensors() {
  int16_t t = adcRead(ADC_LM35);
  if (t >= 0 && !isActive(m.state)) {        // nhiệt độ môi trường chỉ cập nhật khi máy nghỉ
    float c = t * ((VREF_MV / 10) / 1023.0f);
    if (c > 5 && c < 50) m.ambient = c;
  }
  // Tốc độ mô phỏng do shared attribute timeScale điều chỉnh, không lấy từ biến trở.
}

// ------------------------------------------------------------- tự kiểm tra lúc bật
void selfTest() {
  Line l1, l2;
  l1.P(PSTR("SMART")); l2.P(PSTR("Washing Machine"));
  lcdShow(l1, l2);
  delay(800);
  l1 = Line(); l2 = Line();
  l1.P(PSTR("TU KIEM TRA..."));
  lcdShow(l1, l2);
  int16_t a0 = adcRead(ADC_BUTTONS);
  if (a0 > 700) btn_armed = true;
  Line r1, r2;
  r1.P(adc_fault ? PSTR("ADC LOI") : PSTR("ADC OK"));
  if (adc_fault) r2.P(PSTR(T_NOI_REF));
  else if (a0 < 46) r2.P(PSTR("A0=0V:" T_R1));
  else r2.P(PSTR("NGUON/NUT OK"));
  lcdShow(r1, r2);
  diag();
}

// ------------------------------------------------------------- setup / loop
void setup() {
  const uint8_t outs[] = {PIN_VALVE, PIN_PUMP, PIN_HEATER, PIN_FAN, PIN_MOTOR, PIN_LED_GREEN, PIN_LED_RED, PIN_BUZZER};
  for (uint8_t i = 0; i < sizeof outs; i++) pinMode(outs[i], OUTPUT);
  pinMode(PIN_DOOR, INPUT_PULLUP);
  Serial.begin(9600);
  m.clock = bridgeClock;
  lcd.begin(16, 2);
  Serial.println(F("Smart Washing Machine"));
  Serial.println(F("Go 'help' de xem lenh, 'diag' de kiem tra mach"));
  selfTest();
  int16_t seed = adcRead(ADC_LM35);
  m.seed((seed < 0 ? 1 : seed) * 31 + 7);
  m.setTimeScale(SIMULATION_TIME_SCALE);
  readSensors();
  m.drum_temp = m.water_temp = m.ambient;
  door_last = digitalRead(PIN_DOOR) == LOW;
  if (!door_last) m.door_open = true;
  delay(1500);
  last_tick_ms = millis();
}

void loop() {
  uint32_t now = millis();
  if (now >= next_scan) { next_scan = now + 10; scanButtons(); scanDoor(); }            // (1) nút + cửa
  readSerial();                                                                           // (2) lệnh Serial
  uint32_t real = now - last_tick_ms;                                                     // (3) mô phỏng
  if (real >= 50) {
    if (real > 2000) real = 2000;           // giới hạn mỗi lượt xử lý, phần thời gian dư được giữ lại
    m.tick(real / 1000.0f * m.time_scale);
    last_tick_ms += real;                    // không làm mất thời gian nếu vòng lặp bị trễ
  }
  updateOutputs(now);                                                                     // (4) đầu ra
  if (now >= next_lcd) { next_lcd = now + UI_UPDATE_INTERVAL_MS; updateLcd(); }                            // (5) LCD
  if (now >= next_report) { next_report = now + UI_UPDATE_INTERVAL_MS; readSensors(); flushEvents(); report(); }   // (6) báo cáo
}
