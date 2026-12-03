// =====================================================================
//  wd_app.h - Telemetry JSON + xử lý lệnh RPC cho CoreIoT (dùng ArduinoJson 7)
//  Tạo đúng các trường mà washer_dryer_dashboard.json sử dụng (giống bản Python),
//  nên firmware YoloUno dùng lại nguyên dashboard. Chạy được cả trên máy tính để test.
// =====================================================================
#ifndef WD_APP_H
#define WD_APP_H

#include <ArduinoJson.h>
#include <stdlib.h>
#include "washer_core.h"
#include "wd_text_vi.h"

namespace wd {

class App {
public:
  WasherDryer &m;
  char cmd_vi[96];        // nút vừa bấm, kèm tham số (vd "Chọn chế độ (program=quick15)")
  char cmd_result[160];   // "OK" hoặc lý do bị từ chối
  bool cmd_ok;
  char cmd_time[9];

  explicit App(WasherDryer &machine) : m(machine), cmd_ok(true), q_head(0), q_count(0) {
    strcpy(cmd_vi, "Chưa có lệnh"); cmd_result[0] = 0; strcpy(cmd_time, "--:--:--");
    m.hook = onEvent; m.hook_ctx = this;      // ghép chữ sự kiện ngay khi xảy ra
  }

  // ------------------------------------------------------------ telemetry
  void telemetry(JsonObject t) {
    uint8_t st = m.state, sp = m.shownProgram();
    char b[200];
    t["state"] = STATE_KEY[st];
    if (st == PAUSED) { snprintf(b, sizeof b, "%s (%s)", STATE_VI[st], STATE_VI[m.paused_from]); t["state_vi"] = b; }
    else t["state_vi"] = STATE_VI[st];
    t["state_code"] = st;
    t["phase_code"] = m.phaseCode();
    t["program"] = m.program_key != NO_PROGRAM ? PROGRAM_VI[m.program_key] : "-";
    static const char *const LED[3] = {"green_steady", "green_blink", "red_blink"};
    t["led_mode"] = LED[m.ledMode()];
    t["intensity"] = m.intensity;
    t["intensity_vi"] = INTENSITY_VI[m.intensity];
    t["motor_load"] = r1((m.motor_rpm < 1400 ? m.motor_rpm : 1400) / 14.0);
    uint32_t now = m.clock ? m.clock() : 0;
    if (now) {
      int Y, Mo, D, h, mi, s; splitTime(now, Y, Mo, D, h, mi, s);
      snprintf(b, sizeof b, "%02d:%02d:%02d", h, mi, s); t["rtc_time"] = b;
      snprintf(b, sizeof b, "%02d/%02d/%04d", D, Mo, Y); t["rtc_date"] = b;
    } else { t["rtc_time"] = "--:--:--"; t["rtc_date"] = "--/--/----"; }
    timerText(b, sizeof b); t["timer_text"] = b;
    t["water_level"] = r1(m.water_level);
    t["water_temp"] = r1(m.water_temp);
    t["drum_temp"] = r1(m.drum_temp);
    t["humidity"] = r1(m.humidity);
    t["cloth_moisture"] = r1(m.cloth_moisture);
    t["motor_rpm"] = (long)lround(m.motor_rpm);
    t["vibration"] = round(m.vibration * 100.0) / 100.0;
    t["heater"] = m.heater; t["fan"] = m.fan; t["pump"] = m.pump; t["inlet_valve"] = m.inlet_valve;
    t["door_open"] = m.door_open; t["door_locked"] = m.door_locked;
    t["power_w"] = (long)lround(m.power_w);
    t["energy_kwh"] = round(m.energy_kwh * 1000.0) / 1000.0;
    t["water_used_l"] = r1(m.water_used_l);
    t["load_kg"] = r1(m.load_kg);
    t["progress"] = r1(m.progress());
    t["remaining_min"] = r1(m.remainingS() / 60.0);
    t["fault_code"] = FAULT_KEY[m.fault_code];
    alarmText(sp, b, sizeof b);
    t["alarm"] = b[0] ? b : "Bình thường";
    t["alarm_level"] = m.alarmLevel();
    uint8_t ds = m.detergentStatus();
    t["detergent_ok"] = ds != 2;
    t["detergent_vi"] = DETERGENT_VI[ds];
    t["plan_program"] = PROGRAM_VI[sp];
    t["plan_total_min"] = planMinutes(sp);
    float dry = m.dryTemp(sp), wash = m.washTemp(sp);
    t["plan_dry_temp"] = isnan(dry) ? 0.0 : (double)dry;
    if (isnan(dry)) t["plan_dry_temp_vi"] = "Không sấy";
    else { snprintf(b, sizeof b, "%d °C", (int)dry); t["plan_dry_temp_vi"] = b; }
    t["plan_dry_temp_src"] = isnan(dry) ? "" : (isnan(m.user_dry_temp) ? "Mặc định chế độ" : "Người dùng chỉnh");
    if (isnan(wash)) t["plan_wash_temp_vi"] = "Không giặt";
    else { snprintf(b, sizeof b, "%d °C", (int)wash); t["plan_wash_temp_vi"] = b; }
    char html[900]; planHtml(sp, html, sizeof html); t["plan_html"] = html;
    t["last_cmd_vi"] = cmd_vi;
    t["last_cmd_result"] = cmd_result;
    t["last_cmd_ok"] = cmd_ok;
    t["last_cmd_time"] = cmd_time;
    t["cmd_count"] = m.cmd_count;
  }

  // Chỉ chép các trường đã khác lần gửi trước (full = chép hết). Cập nhật prev.
  static size_t changedFields(JsonObjectConst cur, JsonDocument &prev, JsonObject out, bool full) {
    size_t n = 0;
    for (JsonPairConst kv : cur) {
      JsonVariantConst old = prev[kv.key()];
      if (full || old.isNull() || old != kv.value()) { out[kv.key()] = kv.value(); n++; }
    }
    prev.set(cur);
    return n;
  }

  // Lấy sự kiện đang chờ thành các bản ghi {ts, values:{last_event}} (mỗi bản ghi 1 timestamp riêng)
  size_t eventRecords(JsonArray arr, uint64_t ts_ms) {
    size_t n = q_count, k = 0;
    while (q_count) {
      JsonObject r = arr.add<JsonObject>();
      if (ts_ms) r["ts"] = ts_ms - n + k;
      r["values"]["last_event"] = q[q_head];
      q_head = (q_head + 1) % EVQ; q_count--; k++;
    }
    return k;
  }
  size_t pendingEvents() const { return q_count; }

  // ------------------------------------------------------------ RPC
  // Trả về true nếu cần gửi telemetry ngay. resp: {"success","message","state"} hoặc telemetry (getState)
  void handleRpc(const char *method, JsonVariantConst raw_params, JsonDocument &resp) {
    JsonDocument pdoc;
    JsonVariantConst params = raw_params;
    if (raw_params.is<const char *>()) {                       // params gửi dạng chuỗi JSON
      if (deserializeJson(pdoc, raw_params.as<const char *>()) == DeserializationError::Ok) params = pdoc.as<JsonVariantConst>();
      else params = JsonVariantConst();
    }
    if (!params.is<JsonObjectConst>()) { pdoc.clear(); params = pdoc.to<JsonObject>(); }
    JsonObjectConst p = params.as<JsonObjectConst>();

    uint8_t mid = M_UNKNOWN, err = OK;
    for (uint8_t i = 0; i < M_UNKNOWN; i++) if (method && !strcmp(method, METHOD_KEY[i])) { mid = i; break; }
    char extra[64] = ""; char msg[160];
    float v;

    switch (mid) {
      case M_SELECT: {
        uint8_t prog = programFromKey(p["program"].as<const char *>());
        if (prog >= NUM_PROGRAMS) { err = E_BAD_PROGRAM; strOf(p["program"], extra, sizeof extra, "None"); }
        else err = m.selectProgram(prog);
        break;
      }
      case M_DETERGENT: err = m.addDetergent(); break;
      case M_DRYTEMP: {
        float val = NAN, delta = 0;
        bool bad = false;
        if (!p["value"].isNull()) { if (!num(p["value"], val)) bad = true; }
        else if (!p["delta"].isNull()) { if (!num(p["delta"], delta)) bad = true; }
        err = bad ? (uint8_t)E_BAD_VALUE : m.setDryTemp(val, delta);
        if (err == E_BAD_VALUE) strcpy(extra, "Nhiệt độ sấy không hợp lệ");
        break;
      }
      case M_START: {
        uint8_t prog = programFromKey(p["program"].as<const char *>());
        if (prog == 0xFE) { err = E_BAD_PROGRAM; strOf(p["program"], extra, sizeof extra, "None"); }
        else err = m.start(prog);
        break;
      }
      case M_PAUSE: err = m.pause(); break;
      case M_RESUME: err = m.resume(); break;
      case M_STOP: err = m.stop(); break;
      case M_RESET: err = m.reset(); break;
      case M_OPEN_DOOR: err = m.openDoor(); break;
      case M_CLOSE_DOOR: err = m.closeDoor(); break;
      case M_CLEAR_FAULT: err = m.clearFault(); break;
      case M_INTENSITY:
        err = num(p["level"], v) && v == (int)v ? m.setIntensity((int)v) : (uint8_t)E_INTENSITY_RANGE;
        break;
      case M_TIMER: {
        uint8_t prog = programFromKey(p["program"].as<const char *>());
        if (prog == 0xFE) { err = E_BAD_PROGRAM; strOf(p["program"], extra, sizeof extra, "None"); break; }
        const char *at = p["at"].as<const char *>();
        if (at && *at) {
          int hh = -1, mm = -1; char tail = 0;
          if (sscanf(at, "%d:%d%c", &hh, &mm, &tail) != 2) { hh = -1; }
          err = m.setTimerAt(hh, mm, prog);
        } else {
          err = num(p["minutes"], v) ? m.setTimerMinutes(v, prog) : (uint8_t)E_BAD_VALUE;
          if (err == E_BAD_VALUE) strcpy(extra, "Số phút hẹn không hợp lệ");
        }
        break;
      }
      case M_CANCEL_TIMER: err = m.cancelTimer(); break;
      case M_SIM_FAULT: {
        uint8_t bit = injectFromName(p["type"].as<const char *>());
        err = bit == 0xFF ? (uint8_t)E_BAD_FAULT : m.simulateFault(bit);
        break;
      }
      case M_GET_STATE: break;
      default:
        err = E_UNKNOWN_METHOD; snprintf(extra, sizeof extra, "%s", method ? method : "None");
    }

    if (err == E_BAD_VALUE && extra[0]) snprintf(msg, sizeof msg, "%s", extra);
    else if (err == OK && mid == M_SIM_FAULT && injectFromName(p["type"].as<const char *>()) == 0) strcpy(msg, "Đã tắt giả lập lỗi");
    else if (err == OK && mid == M_GET_STATE) strcpy(msg, "Đã gửi trạng thái");
    else errText(m, err, msg, sizeof msg, extra);

    if (err == OK && mid != M_GET_STATE) m.tick(0.001f);    // cập nhật cảm biến ngay, không chờ chu kỳ sau
    logCmd(mid, method, p, err == OK, msg);

    resp.clear();
    if (mid == M_GET_STATE) { telemetry(resp.to<JsonObject>()); return; }
    resp["success"] = err == OK;
    resp["message"] = msg;
    resp["state"] = STATE_KEY[m.state];
  }

  // Áp dụng shared attributes: washTemp, dryTemp, spinSpeed, timeScale (sai kiểu -> bỏ qua)
  void applyShared(JsonObjectConst a) {
    float v;
    if (num(a["washTemp"], v)) m.setWashTempCfg(v);
    if (num(a["dryTemp"], v)) m.setDryTempCfg(v);
    if (num(a["spinSpeed"], v)) m.setSpinCfg(v);
    if (num(a["timeScale"], v)) m.setTimeScale(v);
  }

  void timerText(char *b, size_t n) const {
    if (m.state != WAITING) { snprintf(b, n, "Không hẹn giờ"); return; }
    if (m.timer_at) { int Y, Mo, D, h, mi, s; splitTime(m.timer_at, Y, Mo, D, h, mi, s); snprintf(b, n, "Chạy lúc %02d:%02d", h, mi); }
    else snprintf(b, n, "Còn %u phút", (unsigned)m.timerMinutesLeft());
  }

  void alarmText(uint8_t sp, char *b, size_t n) const {
    b[0] = 0;
    if (m.spin_limited) append(b, n, "Lệch tải - đã giảm tốc vắt");
    if (m.state == FAULT) append(b, n, FAULT_TEXT[m.fault_code]);
    if (isIdle(m.state) && needsDetergent(sp) && !m.detergent) append(b, n, "Chưa đổ xà phòng");
  }

  void planHtml(uint8_t p, char *b, size_t n) const {
    ProgramDef d; loadProgram(p, d);
    static const char *const CLS[3] = {"todo", "cur", "done"};
    size_t len = 0; b[0] = 0;
    for (uint8_t i = 0; i < d.n && len < n; i++)
      len += snprintf(b + len, n - len, "<span class='c %s'>%s %d'</span>", CLS[m.planStepStatus(p, i)],
                      STEP_LABEL[d.plan[i].st], d.plan[i].minutes);
  }

  static double r1(double x) { return round(x * 10.0) / 10.0; }

private:
  // Hàng đợi chữ sự kiện chưa gửi (giữ tối đa EVQ sự kiện mới nhất khi mất mạng)
  static const uint8_t EVQ = 40;
  char q[EVQ][200]; uint8_t q_head, q_count;

  static void onEvent(void *ctx, const Event &e) {
    App *a = (App *)ctx;
    if (a->q_count == EVQ) { a->q_head = (a->q_head + 1) % EVQ; a->q_count--; }   // bỏ sự kiện cũ nhất
    eventText(a->m, e, a->q[(a->q_head + a->q_count) % EVQ], sizeof a->q[0], a->cmd_vi, a->cmd_result);
    a->q_count++;
  }

  static void append(char *b, size_t n, const char *s) {
    size_t l = strlen(b);
    if (l) l += snprintf(b + l, n - l, "; ");
    if (l < n) snprintf(b + l, n - l, "%s", s);
  }

  // Số từ JSON: nhận cả số và chuỗi số ("60"); null/chuỗi sai -> false
  static bool num(JsonVariantConst v, float &out) {
    if (v.is<float>() || v.is<long>()) { out = v.as<float>(); return !isnan(out); }
    if (v.is<const char *>()) {
      const char *s = v.as<const char *>(); char *end;
      double d = strtod(s, &end);
      while (*end == ' ') end++;
      if (end != s && !*end) { out = (float)d; return true; }
    }
    return false;
  }

  static void strOf(JsonVariantConst v, char *out, size_t n, const char *null_txt) {
    if (v.isNull()) snprintf(out, n, "%s", null_txt);
    else if (v.is<const char *>()) snprintf(out, n, "%s", v.as<const char *>());
    else serializeJson(v, out, n);
  }

  void logCmd(uint8_t mid, const char *method, JsonObjectConst p, bool ok, const char *msg) {
    char detail[80] = ""; size_t l = 0;
    for (JsonPairConst kv : p) {
      if (l) l += snprintf(detail + l, sizeof detail - l, ", ");
      if (l >= sizeof detail) break;
      l += snprintf(detail + l, sizeof detail - l, "%s=", kv.key().c_str());
      if (l >= sizeof detail) break;
      char val[32]; strOf(kv.value(), val, sizeof val, "None");
      l += snprintf(detail + l, sizeof detail - l, "%s", val);
      if (l >= sizeof detail) break;
    }
    const char *label = mid < M_UNKNOWN ? CMD_LABEL[mid] : (method ? method : "None");
    if (detail[0]) snprintf(cmd_vi, sizeof cmd_vi, "%s (%s)", label, detail);
    else snprintf(cmd_vi, sizeof cmd_vi, "%s", label);
    cmd_ok = ok;
    snprintf(cmd_result, sizeof cmd_result, "%s", ok ? "OK" : msg);
    uint32_t now = m.clock ? m.clock() : 0;
    if (now) { int Y, Mo, D, h, mi, s; splitTime(now, Y, Mo, D, h, mi, s); snprintf(cmd_time, sizeof cmd_time, "%02d:%02d:%02d", h, mi, s); }
    m.logCmd(mid, ok ? OK : 1);
  }
};

}  // namespace wd
#endif
