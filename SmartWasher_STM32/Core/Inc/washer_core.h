// =====================================================================
//  washer_core.h  -  Lõi máy giặt sấy: FSM + mô hình vật lý + logic an toàn
// ---------------------------------------------------------------------
//  Port từ washer_dryer_sim.py (bản Python). Không phụ thuộc Arduino,
//  dùng chung cho: YoloUno (ESP32-S3), Arduino Uno trong Proteus, máy tính (test).
//  - Không cấp phát động, không dùng STL, không dùng chuỗi: mọi thông báo là mã số,
//    mỗi nền tảng tự đổi mã thành chữ (ESP32: tiếng Việt UTF-8, LCD: ASCII).
//  - Bảng chế độ đặt trong flash (PROGMEM) để tiết kiệm RAM trên ATmega328P.
// =====================================================================
#ifndef WASHER_CORE_H
#define WASHER_CORE_H

#include <stdint.h>
#include <string.h>
#include <math.h>

#if defined(__AVR__)
  #include <avr/pgmspace.h>
  #define WD_PROGMEM PROGMEM
  #define WD_MEMCPY_P(dst, src, n) memcpy_P((dst), (src), (n))
#else
  #define WD_PROGMEM
  #define WD_MEMCPY_P(dst, src, n) memcpy((dst), (src), (n))
#endif

#ifndef WD_EVENT_QUEUE
  #if defined(__AVR__)
    #define WD_EVENT_QUEUE 8
  #else
    #define WD_EVENT_QUEUE 100      // giống MAX_PENDING_EVENTS của bản Python
  #endif
#endif

namespace wd {

// ----------------------------------------------------------------- hằng số
static const float AMBIENT_DEFAULT_C = 28.0f;
static const float DRUM_CAPACITY_L   = 50.0f;
static const float OVERHEAT_LIMIT_C  = 85.0f;
static const float DOOR_SAFE_TEMP_C  = 50.0f;
static const float VIBRATION_LIMIT   = 8.0f;
static const float DRY_TARGET_MOISTURE = 3.0f;
static const float COOL_DONE_C       = 45.0f;
static const float DRY_TEMP_MIN = 40.0f, DRY_TEMP_MAX = 80.0f;
static const float WASH_TEMP_MIN = 20.0f, WASH_TEMP_MAX = 90.0f;
static const float SPIN_MIN = 400.0f, SPIN_MAX = 1400.0f;
static const uint16_t MAX_TIMER_MIN = 24 * 60;
static const uint16_t RECOVERY_DRAIN_S = 180, RECOVERY_COOL_S = 300;

enum State : uint8_t {
  IDLE = 0, FILLING = 1, WASHING = 2, DRAINING = 3, RINSING = 4, SPINNING = 5,
  DRYING = 6, COOLING = 7, DONE = 8, PAUSED = 9, FAULT = 10, WAITING = 11, NUM_STATES = 12
};

enum Program : uint8_t { QUICK15 = 0, NORMAL45, FULL90, BLANKET120, WASH30, DRY40, NUM_PROGRAMS, NO_PROGRAM = 0xFF };

enum FaultCode : uint8_t { F_NONE = 0, F_OVERHEAT, F_FILL_TIMEOUT, F_DRAIN_BLOCKED, F_DOOR_OPEN };

// Lỗi giả lập (bit)
enum Inject : uint8_t { INJ_OVERHEAT = 1, INJ_NO_WATER = 2, INJ_DRAIN_BLOCKED = 4, INJ_UNBALANCE = 8, INJ_DOOR = 16 };

// Kết quả lệnh (0 = thành công)
enum Err : uint8_t {
  OK = 0, E_BAD_PROGRAM, E_BUSY, E_DOOR_OPEN, E_NO_DETERGENT, E_SELECT_BUSY, E_DETERGENT_RUNNING,
  E_NO_DRY_STEP, E_BAD_VALUE, E_DRY_RANGE, E_TIMER_BUSY, E_TIMER_RANGE, E_BAD_TIME, E_NO_TIMER,
  E_INTENSITY_RUNNING, E_INTENSITY_RANGE, E_PAUSE_STATE, E_PAUSE_RECOVERY, E_NOT_PAUSED, E_RESUME_DOOR,
  E_STOP_FAULT, E_RESET_DOOR, E_DOOR_LOCKED, E_NO_FAULT, E_CLEAR_DOOR, E_BAD_FAULT, E_NO_CLOCK,
  E_UNKNOWN_METHOD, NUM_ERRS
};

// Lệnh (dùng cho nhật ký nút bấm)
enum Method : uint8_t {
  M_SELECT = 0, M_DETERGENT, M_DRYTEMP, M_START, M_PAUSE, M_RESUME, M_STOP, M_RESET, M_OPEN_DOOR,
  M_CLOSE_DOOR, M_CLEAR_FAULT, M_INTENSITY, M_TIMER, M_CANCEL_TIMER, M_SIM_FAULT, M_GET_STATE,
  M_UNKNOWN, NUM_METHODS
};

// Sự kiện (mỗi nền tảng tự định dạng thành chữ)
enum EventCode : uint8_t {
  EV_SELECT,        // a=program, b=phút
  EV_REMIND_DETERGENT,
  EV_DRY_SET,       // a=nhiệt đặt, b=nhiệt hiệu dụng
  EV_DETERGENT,
  EV_START,         // a=program, b=khối lượng*10
  EV_TIMER_MIN,     // a=program, b=phút
  EV_TIMER_AT,      // a=program, b=hh*60+mm
  EV_TIMER_CANCEL,
  EV_TIMER_FAIL,    // a=Err
  EV_INTENSITY,     // a=level
  EV_PAUSE, EV_RESUME, EV_STOP, EV_RESET,
  EV_CLEAR_FAULT,   // a=FaultCode
  EV_SIM_FAULT,     // a=Inject bit
  EV_SIM_OFF,
  EV_DONE,          // a=program
  EV_FAULT,         // a=FaultCode
  EV_UNBALANCE,
  EV_CMD,           // a=Method, b=Err
  NUM_EVENTS
};

struct Event { uint8_t code; int16_t a; int16_t b; };

struct PlanStep { uint8_t st; uint8_t minutes; };
struct ProgramDef {
  uint8_t wash_temp;     // 0 = không giặt
  uint8_t dry_temp;      // 0 = không sấy
  uint16_t spin;         // rpm
  uint8_t n;             // số bước
  PlanStep plan[12];
};

// Bảng chế độ (giống PROGRAMS trong Python). Tổng phút = thời gian chạy.
static const ProgramDef PROGRAMS[NUM_PROGRAMS] WD_PROGMEM = {
  /* quick15 */    {30, 75, 800, 6, {{FILLING,1},{WASHING,4},{DRAINING,1},{SPINNING,2},{DRYING,6},{COOLING,1}}},
  /* normal45 */   {40, 70, 1000, 9, {{FILLING,2},{WASHING,12},{DRAINING,1},{FILLING,2},{RINSING,4},{DRAINING,1},
                                       {SPINNING,4},{DRYING,16},{COOLING,3}}},
  /* full90 */     {40, 65, 1200, 12, {{FILLING,2},{WASHING,25},{DRAINING,2},{FILLING,2},{RINSING,5},{DRAINING,2},
                                        {FILLING,2},{RINSING,5},{DRAINING,2},{SPINNING,6},{DRYING,33},{COOLING,4}}},
  /* blanket120 */ {40, 60, 800, 12, {{FILLING,3},{WASHING,35},{DRAINING,2},{FILLING,3},{RINSING,6},{DRAINING,2},
                                       {FILLING,3},{RINSING,6},{DRAINING,2},{SPINNING,8},{DRYING,45},{COOLING,5}}},
  /* wash30 */     {40, 0, 1000, 7, {{FILLING,2},{WASHING,12},{DRAINING,1},{FILLING,2},{RINSING,5},{DRAINING,1},
                                      {SPINNING,7}}},
  /* dry40 */      {0, 70, 0, 2, {{DRYING,36},{COOLING,4}}},
};

struct IntensityDef { uint8_t tumble; float spin_k; int8_t dry_dt; };
static const IntensityDef INTENSITY[4] = {
  {50, 1.0f, 0}, {35, 0.75f, -10}, {50, 1.0f, 0}, {65, 1.0f, 5}     // chỉ số 1..3
};

inline void loadProgram(uint8_t p, ProgramDef &out) { WD_MEMCPY_P(&out, &PROGRAMS[p], sizeof(ProgramDef)); }
inline uint16_t planMinutes(uint8_t p) {
  ProgramDef d; loadProgram(p, d); uint16_t s = 0;
  for (uint8_t i = 0; i < d.n; i++) s += d.plan[i].minutes;
  return s;
}
inline bool needsDetergent(uint8_t p) { ProgramDef d; loadProgram(p, d); return d.wash_temp != 0; }
inline bool hasDrying(uint8_t p) { ProgramDef d; loadProgram(p, d); return d.dry_temp != 0; }

inline bool isRunning(uint8_t s) { return s >= FILLING && s <= COOLING; }
inline bool isActive(uint8_t s)  { return isRunning(s) || s == PAUSED; }
inline bool isIdle(uint8_t s)    { return s == IDLE || s == DONE || s == WAITING; }

struct Step { uint8_t st; uint16_t dur; uint8_t target; uint16_t rpm; };

// =====================================================================
class WasherDryer {
public:
  // Đồng hồ thời gian thực (giây kể từ 1970, giờ địa phương). Trả 0 nếu không có RTC.
  typedef uint32_t (*ClockFn)();
  ClockFn clock;
  // Tùy chọn: nhận sự kiện ngay khi xảy ra (ESP32 dùng để ghép chữ đúng thời điểm).
  // Khi đã đăng ký hook, sự kiện không vào hàng đợi mã số nữa.
  typedef void (*EventHook)(void *ctx, const Event &e);
  EventHook hook; void *hook_ctx;

  // ---- trạng thái chu trình
  uint8_t state, paused_from, program_key, selected, intensity;
  Step steps[12];
  uint8_t n_steps, step_idx;
  float step_t, total_t;
  bool recovering;
  // ---- vật lý / cảm biến
  float ambient;
  float water_level, water_temp, drum_temp, humidity, cloth_moisture, motor_rpm, vibration, power_w;
  float energy_kwh, water_used_l, load_kg;
  bool heater, fan, pump, inlet_valve, door_open, door_locked, spin_limited, detergent;
  uint8_t fault_code, injected;
  // ---- cấu hình
  float cfg_wash_temp, cfg_dry_temp, user_dry_temp, cfg_spin;   // NAN = không đặt
  float time_scale;
  // ---- hẹn giờ
  float timer_left_s; uint32_t timer_at; uint8_t timer_program;
  // ---- nhật ký lệnh
  uint16_t cmd_count; uint8_t last_cmd, last_err; int16_t last_arg; uint32_t last_cmd_time;

  // init_now = false: chưa khởi tạo số thực, phải gọi begin() sau (ESP32: trong setup()).
  // Lý do: trên ESP32-S3, FPU chưa dùng được khi khởi tạo biến toàn cục (trước FreeRTOS) -> panic.
  explicit WasherDryer(ClockFn c = 0, bool init_now = true) : clock(c), hook(0), hook_ctx(0) {
    if (init_now) begin();
  }

  void begin() {
    intensity = 2; selected = NORMAL45; detergent = false; door_open = false; injected = 0;
    energy_kwh = water_used_l = 0; ambient = AMBIENT_DEFAULT_C; time_scale = 60.0f;
    cfg_wash_temp = cfg_dry_temp = user_dry_temp = cfg_spin = NAN;
    cmd_count = 0; last_cmd = M_UNKNOWN; last_err = OK; last_arg = 0; last_cmd_time = 0;
    ev_head = ev_count = 0; rng = 0x2545F491u;
    resetCycle();
  }

  void seed(uint32_t s) { rng = s ? s : 1; }

  // ================================================================ lệnh
  uint8_t selectProgram(uint8_t p) {
    if (p >= NUM_PROGRAMS) return E_BAD_PROGRAM;
    if (state != IDLE && state != DONE) return E_SELECT_BUSY;
    selected = p;
    if (state == DONE) { state = IDLE; program_key = NO_PROGRAM; }   // chuyển bảng điều khiển sang chế độ mới
    user_dry_temp = NAN;
    event(EV_SELECT, p, planMinutes(p));
    if (needsDetergent(p) && !detergent) event(EV_REMIND_DETERGENT);
    return OK;
  }

  // value: đặt tuyệt đối (NAN = dùng delta)
  uint8_t setDryTemp(float value, float delta) {
    uint8_t prog = shownProgram();
    float base = dryBase(prog);
    if (isnan(base)) return E_NO_DRY_STEP;
    float nv = isnan(value) ? base + delta : value;
    if (isnan(nv)) return E_BAD_VALUE;
    if (nv < DRY_TEMP_MIN || nv > DRY_TEMP_MAX) return E_DRY_RANGE;
    user_dry_temp = nv;
    event(EV_DRY_SET, (int16_t)lroundf(nv), (int16_t)lroundf(dryTemp(prog)));
    return OK;
  }

  uint8_t addDetergent() {
    if (isRunning(state)) return E_DETERGENT_RUNNING;
    detergent = true; event(EV_DETERGENT); return OK;
  }

  uint8_t start(uint8_t p = NO_PROGRAM) {
    if (p == NO_PROGRAM) p = selected;
    if (!isIdle(state)) return E_BUSY;
    uint8_t e = checkCanStart(p); if (e) return e;
    resetCycle();
    selected = program_key = p;
    if (needsDetergent(p)) detergent = false;           // xà phòng được dùng hết trong mẻ này
    buildSteps(p);
    load_kg = 4.0f + 3.0f * rand01(); load_kg = roundf(load_kg * 10) / 10;
    cloth_moisture = (steps[0].st == DRYING) ? 60.0f : 10.0f;
    enterStep(0);
    event(EV_START, p, (int16_t)lroundf(load_kg * 10));
    return OK;
  }

  uint8_t setTimerMinutes(float minutes, uint8_t p = NO_PROGRAM) {
    if (p == NO_PROGRAM) p = selected;
    if (!isIdle(state)) return E_TIMER_BUSY;
    uint8_t e = checkCanStart(p); if (e) return e;
    if (isnan(minutes)) return E_BAD_VALUE;
    if (minutes < 1 || minutes > MAX_TIMER_MIN) return E_TIMER_RANGE;
    timer_at = 0; timer_left_s = minutes * 60.0f;
    state = WAITING; timer_program = selected = p;
    event(EV_TIMER_MIN, p, (int16_t)minutes);
    return OK;
  }

  // Hẹn theo giờ thực "HH:MM"; cần RTC. Giờ đã qua -> ngày mai.
  uint8_t setTimerAt(int hh, int mm, uint8_t p = NO_PROGRAM) {
    if (p == NO_PROGRAM) p = selected;
    if (!isIdle(state)) return E_TIMER_BUSY;
    uint8_t e = checkCanStart(p); if (e) return e;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return E_BAD_TIME;
    uint32_t now = clock ? clock() : 0;
    if (!now) return E_NO_CLOCK;
    uint32_t target = now - now % 86400UL + (uint32_t)hh * 3600UL + (uint32_t)mm * 60UL;
    if (target <= now) target += 86400UL;
    timer_at = target; timer_left_s = 0;
    state = WAITING; timer_program = selected = p;
    event(EV_TIMER_AT, p, hh * 60 + mm);
    return OK;
  }

  // Hẹn theo epoch UTC do máy cầu nối cung cấp (Proteus không có RTC tích hợp).
  uint8_t setTimerEpoch(uint32_t target, uint8_t p = NO_PROGRAM) {
    if (p == NO_PROGRAM) p = selected;
    if (!isIdle(state)) return E_TIMER_BUSY;
    uint8_t e = checkCanStart(p); if (e) return e;
    uint32_t now = clock ? clock() : 0;
    if (!now) return E_NO_CLOCK;
    if (target <= now || target - now > 86400UL) return E_BAD_TIME;
    timer_at = target; timer_left_s = 0;
    state = WAITING; timer_program = selected = p;
    event(EV_TIMER_AT, p, (int16_t)((target % 86400UL) / 60UL));
    return OK;
  }

  uint8_t cancelTimer() {
    if (state != WAITING) return E_NO_TIMER;
    state = IDLE; timer_left_s = 0; timer_at = 0; timer_program = NO_PROGRAM;
    event(EV_TIMER_CANCEL); return OK;
  }

  uint8_t setIntensity(int level) {
    if (level < 1 || level > 3) return E_INTENSITY_RANGE;
    if (isActive(state)) return E_INTENSITY_RUNNING;
    intensity = (uint8_t)level; event(EV_INTENSITY, level); return OK;
  }

  uint8_t pause() {
    if (!isRunning(state)) return E_PAUSE_STATE;
    if (recovering) return E_PAUSE_RECOVERY;
    paused_from = state; state = PAUSED; event(EV_PAUSE); return OK;
  }

  uint8_t resume() {
    if (state != PAUSED) return E_NOT_PAUSED;
    if (door_open) return E_RESUME_DOOR;
    state = paused_from; paused_from = IDLE; event(EV_RESUME); return OK;
  }

  uint8_t stop() {
    if (state == WAITING) return cancelTimer();
    if (state == IDLE || state == DONE) return OK;
    if (state == FAULT) return E_STOP_FAULT;
    event(EV_STOP); startRecovery(); return OK;
  }

  uint8_t reset() {
    if (isIdle(state)) { injected = 0; resetCycle(); }
    else {
      if (door_open) return E_RESET_DOOR;
      injected = 0; fault_code = F_NONE; startRecovery();
    }
    event(EV_RESET); return OK;
  }

  uint8_t openDoor()  { if (door_locked) return E_DOOR_LOCKED; door_open = true; return OK; }
  uint8_t closeDoor() { door_open = false; injected &= ~INJ_DOOR; return OK; }

  uint8_t clearFault() {
    if (state != FAULT) return E_NO_FAULT;
    if (door_open) return E_CLEAR_DOOR;
    injected = 0; event(EV_CLEAR_FAULT, fault_code); fault_code = F_NONE; startRecovery(); return OK;
  }

  // bit = 0 -> tắt mọi lỗi giả lập
  uint8_t simulateFault(uint8_t bit) {
    if (bit == 0) { injected = 0; return OK; }     // như bản Python: không ghi sự kiện riêng
    if (bit != INJ_OVERHEAT && bit != INJ_NO_WATER && bit != INJ_DRAIN_BLOCKED && bit != INJ_UNBALANCE && bit != INJ_DOOR)
      return E_BAD_FAULT;
    injected |= bit;
    if (bit == INJ_DOOR) door_open = true;
    event(EV_SIM_FAULT, bit); return OK;
  }

  // Nhật ký mỗi lần bấm nút (gọi sau khi thực hiện lệnh)
  void logCmd(uint8_t method, uint8_t err, int16_t arg = 0) {
    cmd_count++; last_cmd = method; last_err = err; last_arg = arg;
    last_cmd_time = clock ? clock() : 0;
    event(EV_CMD, method, err);
  }

  // Áp dụng shared attribute (giá trị ngoài dải bị kẹp)
  void setWashTempCfg(float v)  { if (!isnan(v)) cfg_wash_temp = clampf(v, WASH_TEMP_MIN, WASH_TEMP_MAX); }
  void setDryTempCfg(float v)   { if (!isnan(v)) cfg_dry_temp = clampf(v, DRY_TEMP_MIN, DRY_TEMP_MAX); }
  void setSpinCfg(float v)      { if (!isnan(v)) cfg_spin = clampf(v, SPIN_MIN, SPIN_MAX); }
  void setTimeScale(float v)    { if (!isnan(v)) time_scale = clampf(v, 1.0f, 200.0f); }

  // ============================================================ mô phỏng
  void tick(float dt) { while (dt > 0) { float h = dt < 1.0f ? dt : 1.0f; step(h); dt -= h; } }

  // ============================================================ báo cáo
  uint8_t ledMode() const { return state == FAULT ? 2 : (isRunning(state) ? 1 : 0); }  // 0 xanh đứng, 1 xanh nháy, 2 đỏ nháy

  float remainingS() const {
    if (!isActive(state)) return 0;
    float rem = 0;
    for (uint8_t i = step_idx; i < n_steps; i++) {
      float d = steps[i].dur;
      rem += (i == step_idx) ? (d - step_t > 0 ? d - step_t : 0) : d;
    }
    return rem;
  }

  float progress() const {
    if (state == DONE) return 100;
    if (total_t == 0 || state == IDLE || state == WAITING) return 0;
    float rem = remainingS();
    return 100.0f * total_t / (total_t + rem);
  }

  uint8_t shownProgram() const {
    if (program_key != NO_PROGRAM && (isActive(state) || state == DONE || state == FAULT)) return program_key;
    return selected;
  }

  // Giai đoạn hiển thị: tạm dừng/lỗi vẫn giữ giai đoạn đang dở
  uint8_t phaseCode() const {
    if (state == PAUSED) return paused_from;
    if (state == FAULT && n_steps) return steps[step_idx].st;
    return state;
  }

  float dryBase(uint8_t p) const {
    ProgramDef d; loadProgram(p, d);
    if (!d.dry_temp) return NAN;
    if (!isnan(user_dry_temp)) return user_dry_temp;
    if (!isnan(cfg_dry_temp)) return cfg_dry_temp;
    return d.dry_temp;
  }
  float dryTemp(uint8_t p) const {
    float b = dryBase(p); if (isnan(b)) return NAN;
    return clampf(b + INTENSITY[intensity].dry_dt, DRY_TEMP_MIN, DRY_TEMP_MAX);
  }
  float washTemp(uint8_t p) const {
    ProgramDef d; loadProgram(p, d);
    if (!d.wash_temp) return NAN;
    return isnan(cfg_wash_temp) ? d.wash_temp : cfg_wash_temp;
  }

  // Cảnh báo (bit): 1 = lệch tải, 2 = lỗi, 4 = chưa đổ xà phòng
  uint8_t alarmBits() const {
    uint8_t b = 0;
    if (spin_limited) b |= 1;
    if (state == FAULT) b |= 2;
    if (isIdle(state) && needsDetergent(shownProgram()) && !detergent) b |= 4;
    return b;
  }
  uint8_t alarmLevel() const { return state == FAULT ? 2 : (alarmBits() ? 1 : 0); }

  // 0 = xà phòng đang dùng, 1 = đã đổ, 2 = CHƯA ĐỔ, 3 = không cần
  uint8_t detergentStatus() const {
    if ((isActive(state) || state == FAULT) && program_key != NO_PROGRAM && needsDetergent(program_key)) return 0;
    if (detergent) return 1;
    if (needsDetergent(shownProgram())) return 2;
    return 3;
  }

  // Trạng thái bước i trong kế hoạch chế độ p: 0 chờ, 1 đang làm, 2 đã xong
  uint8_t planStepStatus(uint8_t p, uint8_t i) const {
    bool in_cycle = program_key == p && !recovering;
    int cur;
    ProgramDef d; loadProgram(p, d);
    if (in_cycle && state == DONE) cur = d.n;
    else if (in_cycle && (isActive(state) || state == FAULT)) cur = step_idx;
    else cur = -1;
    if (cur < 0 || (int)i > cur) return 0;
    return (int)i < cur ? 2 : 1;
  }

  uint16_t timerMinutesLeft() const { return (uint16_t)ceilf(timer_left_s / 60.0f); }

  // ---- hàng đợi sự kiện
  bool popEvent(Event &e) {
    if (!ev_count) return false;
    e = evq[ev_head]; ev_head = (ev_head + 1) % WD_EVENT_QUEUE; ev_count--; return true;
  }
  uint8_t pendingEvents() const { return ev_count; }

private:
  Event evq[WD_EVENT_QUEUE];
  uint8_t ev_head, ev_count;
  uint32_t rng;
  float dry_rate, cool_rate;
  bool last_heater;

  static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

  float rand01() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng & 0xFFFFFF) / 16777216.0f; }
  float gauss(float sigma) {   // xấp xỉ phân phối chuẩn (tổng 12 số đều - 6)
    float s = 0; for (uint8_t i = 0; i < 12; i++) s += rand01();
    return (s - 6.0f) * sigma;
  }

  void event(uint8_t code, int16_t a = 0, int16_t b = 0) {
    if (hook) { Event e = {code, a, b}; hook(hook_ctx, e); return; }
    uint8_t idx = (ev_head + ev_count) % WD_EVENT_QUEUE;
    if (ev_count == WD_EVENT_QUEUE) { ev_head = (ev_head + 1) % WD_EVENT_QUEUE; ev_count--; }   // bỏ sự kiện cũ nhất
    evq[idx].code = code; evq[idx].a = a; evq[idx].b = b; ev_count++;
  }

  void resetCycle() {
    state = IDLE; paused_from = IDLE; program_key = NO_PROGRAM; n_steps = 0; step_idx = 0;
    step_t = total_t = 0; recovering = false;
    water_level = 0; water_temp = drum_temp = ambient; humidity = 55; cloth_moisture = 0;
    motor_rpm = vibration = power_w = 0;
    heater = fan = pump = inlet_valve = door_locked = false;
    fault_code = F_NONE; spin_limited = false; load_kg = 0;
    timer_left_s = 0; timer_at = 0; timer_program = NO_PROGRAM;
    last_heater = false; dry_rate = cool_rate = 0;
  }

  uint8_t checkCanStart(uint8_t p) const {
    if (p >= NUM_PROGRAMS) return E_BAD_PROGRAM;
    if (door_open) return E_DOOR_OPEN;
    if (needsDetergent(p) && !detergent) return E_NO_DETERGENT;
    return OK;
  }

  void buildSteps(uint8_t p) {
    ProgramDef d; loadProgram(p, d);
    n_steps = d.n;
    for (uint8_t i = 0; i < d.n; i++) {
      Step &s = steps[i];
      s.st = d.plan[i].st; s.dur = (uint16_t)d.plan[i].minutes * 60; s.target = 0; s.rpm = 0;
      if (s.st == FILLING) {
        uint8_t nxt = (i + 1 < d.n) ? d.plan[i + 1].st : (uint8_t)WASHING;
        s.target = (nxt == WASHING) ? 60 : 55;
      } else if (s.st == SPINNING) {
        s.rpm = (uint16_t)(d.spin * INTENSITY[intensity].spin_k);
      }
    }
  }

  void startRecovery() {
    n_steps = 0;
    if (water_level > 0.5f) { steps[n_steps].st = DRAINING; steps[n_steps].dur = RECOVERY_DRAIN_S; n_steps++; }
    if (drum_temp > DOOR_SAFE_TEMP_C) { steps[n_steps].st = COOLING; steps[n_steps].dur = RECOVERY_COOL_S; n_steps++; }
    paused_from = IDLE; recovering = true;
    if (n_steps) enterStep(0); else finish();
  }

  void enterStep(uint8_t idx) {
    step_idx = idx; step_t = 0; state = steps[idx].st;
    dry_rate = cool_rate = 0;
    if (state == DRYING && cloth_moisture > DRY_TARGET_MOISTURE)
      dry_rate = logf(cloth_moisture / DRY_TARGET_MOISTURE) / steps[idx].dur;
    if (state == COOLING && drum_temp > COOL_DONE_C)
      cool_rate = logf((drum_temp - ambient) / (COOL_DONE_C - 1 - ambient)) / steps[idx].dur;
  }

  void nextStep() { if (step_idx + 1 < n_steps) enterStep(step_idx + 1); else finish(); }

  void finish() {
    bool to_idle = recovering; recovering = false;
    state = to_idle ? IDLE : DONE;
    if (!to_idle) event(EV_DONE, program_key);
  }

  void fault(uint8_t code) {
    fault_code = code; state = FAULT; recovering = false; heater = inlet_valve = false;
    event(EV_FAULT, code);
  }

  void checkTimer(float h) {
    uint32_t now = (timer_at && clock) ? clock() : 0;
    bool due = timer_at ? (now >= timer_at) : (timer_left_s - h <= 0);
    timer_left_s -= h; if (timer_left_s < 0) timer_left_s = 0;
    if (due) {
      uint8_t e = start(timer_program);
      if (e) {
        state = IDLE; timer_left_s = 0; timer_at = 0; timer_program = NO_PROGRAM;
        event(EV_TIMER_FAIL, e);
      }
    }
  }

  void step(float h) {
    if (state == WAITING) checkTimer(h);

    uint8_t st = state;
    heater = fan = pump = inlet_valve = false;
    float target_rpm = 0, evap = 0;

    if (door_open && isRunning(st)) { fault(F_DOOR_OPEN); st = state; }

    if (isRunning(st)) {
      step_t += h; total_t += h;
      Step &p = steps[step_idx];
      float tumble = INTENSITY[intensity].tumble;

      if (st == FILLING) {
        float rate = p.target / (0.8f * p.dur);
        if (!(injected & INJ_NO_WATER) && water_level < p.target) {
          inlet_valve = true;
          float nl = water_level + rate * h; if (nl > p.target) nl = p.target;
          water_temp = (water_temp * water_level + ambient * (nl - water_level)) / nl;
          water_used_l += (nl - water_level) / 100.0f * DRUM_CAPACITY_L;
          water_level = nl;
          cloth_moisture += 1.5f * h; if (cloth_moisture > 100) cloth_moisture = 100;
        }
        if (step_t >= p.dur) { if (water_level >= p.target) nextStep(); else fault(F_FILL_TIMEOUT); }

      } else if (st == WASHING || st == RINSING) {
        target_rpm = fmodf(step_t, 15.0f) < 12.0f ? tumble : 0;   // quay 12 s, nghỉ 3 s
        if (st == WASHING) {
          float wt = washTemp(program_key);
          if (water_level > 20 && (water_temp < wt - 0.5f || (last_heater && water_temp < wt + 0.5f))) heater = true;
        }
        if (step_t >= p.dur) nextStep();

      } else if (st == DRAINING) {
        if (!(injected & INJ_DRAIN_BLOCKED) && water_level > 0) {
          pump = true;
          float rate = 60.0f / (0.8f * p.dur); if (rate < 0.8f) rate = 0.8f;
          water_level -= rate * h; if (water_level < 0) water_level = 0;
        }
        if (step_t >= p.dur || (recovering && water_level <= 0)) {
          if (water_level <= 0) nextStep(); else fault(F_DRAIN_BLOCKED);
        }

      } else if (st == SPINNING) {
        float spin = isnan(cfg_spin) ? p.rpm : cfg_spin;
        if (spin_limited && spin > 600) spin = 600;
        target_rpm = step_t > 20 ? spin : tumble;
        pump = true;
        float r = motor_rpm < 1400 ? motor_rpm : 1400;
        float floor_m = 100.0f - r / 1400.0f * 50.0f;
        if (cloth_moisture > floor_m) cloth_moisture -= (cloth_moisture - floor_m) * 0.01f * h;
        if (step_t >= p.dur) nextStep();

      } else if (st == DRYING) {
        target_rpm = tumble; fan = true;
        float set_t = dryTemp(program_key);
        if (injected & INJ_OVERHEAT) heater = true;   // giả lập rơ-le điện trở bị dính
        else if (drum_temp < set_t - 2 || (last_heater && drum_temp < set_t + 2)) heater = true;
        evap = dry_rate * cloth_moisture;
        cloth_moisture -= evap * h; if (cloth_moisture < DRY_TARGET_MOISTURE) cloth_moisture = DRY_TARGET_MOISTURE;
        if (step_t >= p.dur) nextStep();

      } else if (st == COOLING) {
        target_rpm = 30; fan = true;
        if (step_t >= p.dur || (recovering && drum_temp <= COOL_DONE_C)) nextStep();
      }
    }

    // ---- động cơ
    float accel = 25.0f * h;
    if (motor_rpm < target_rpm) { motor_rpm += accel; if (motor_rpm > target_rpm) motor_rpm = target_rpm; }
    else { motor_rpm -= 2 * accel; if (motor_rpm < target_rpm) motor_rpm = target_rpm; }

    // ---- rung
    float unb = (injected & INJ_UNBALANCE) ? 4.0f : 1.0f;
    if (motor_rpm > 0) { vibration = motor_rpm / 1000.0f * 2.5f * unb + gauss(0.15f); if (vibration < 0) vibration = 0; }
    else vibration = 0;
    if (state == SPINNING && vibration > VIBRATION_LIMIT && !spin_limited) { spin_limited = true; event(EV_UNBALANCE); }

    // ---- nhiệt nước
    float water_kg = water_level / 100.0f * DRUM_CAPACITY_L;
    if (water_kg > 0.5f) {
      float heat = (heater && state == WASHING) ? 2000.0f / (4186.0f * water_kg) : 0;
      water_temp += (heat - 0.0008f * (water_temp - ambient)) * h;
    } else {
      water_temp += -0.01f * (water_temp - ambient) * h;
    }

    // ---- nhiệt buồng sấy
    if (state == DRYING) {
      float gain = heater ? ((injected & INJ_OVERHEAT) ? 0.4f : 0.3f) : 0;
      drum_temp += (gain - 0.002f * (drum_temp - ambient) - 0.1f * evap) * h;
    } else if (fan) {
      float k = cool_rate > 0.006f ? cool_rate : 0.006f;
      drum_temp += -k * (drum_temp - ambient) * h;
    } else if (water_kg > 0.5f) {
      drum_temp += 0.05f * (water_temp - drum_temp) * h;
    } else {
      drum_temp += -0.003f * (drum_temp - ambient) * h;
    }
    if (drum_temp > OVERHEAT_LIMIT_C && state != FAULT) { heater = false; fault(F_OVERHEAT); }

    // ---- độ ẩm trong lồng
    float ht;
    if (water_level > 0.5f) ht = 95;
    else if (state == DRYING) { ht = 35.0f + evap * 450.0f; if (ht > 98) ht = 98; }
    else ht = 55;
    humidity += (ht - humidity) * 0.02f * h;

    // ---- công suất & điện năng
    float pw = 0;
    if (heater) pw += (state == WASHING) ? 2000.0f : 1800.0f;
    if (motor_rpm > 0) pw += 80.0f + motor_rpm * 0.35f;
    if (fan) pw += 60;
    if (pump) pw += 40;
    power_w = pw; energy_kwh += pw * h / 3.6e6f;

    // ---- khóa cửa
    door_locked = isActive(state) || water_level > 0.5f || drum_temp > DOOR_SAFE_TEMP_C || motor_rpm > 0;
    last_heater = heater;
  }
};

}  // namespace wd
#endif
