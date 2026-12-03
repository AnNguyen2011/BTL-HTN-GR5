// =====================================================================
//  wd_text_vi.h - Chữ tiếng Việt (UTF-8) cho dashboard CoreIoT
//  Giống các chuỗi trong washer_dryer_sim.py để dashboard hiển thị như nhau.
//  Dùng cho YoloUno (ESP32) và bộ test trên máy tính. Không dùng cho AVR (tốn RAM).
// =====================================================================
#ifndef WD_TEXT_VI_H
#define WD_TEXT_VI_H

#include <stdio.h>
#include <math.h>
#include "washer_core.h"

namespace wd {

static const char *const STATE_KEY[NUM_STATES] = {
  "IDLE", "FILLING", "WASHING", "DRAINING", "RINSING", "SPINNING", "DRYING", "COOLING", "DONE", "PAUSED", "FAULT", "WAITING"};
static const char *const STATE_VI[NUM_STATES] = {
  "Sẵn sàng", "Cấp nước", "Đang giặt", "Xả nước", "Đang giũ", "Đang vắt", "Đang sấy", "Làm nguội", "Hoàn tất",
  "Tạm dừng", "LỖI", "Chờ hẹn giờ"};
static const char *const STEP_LABEL[NUM_STATES] = {
  "", "Cấp nước", "Giặt", "Xả", "Giũ", "Vắt khô", "Sấy", "Làm nguội", "", "", "", ""};

static const char *const PROGRAM_KEY[NUM_PROGRAMS] = {"quick15", "normal45", "full90", "blanket120", "wash30", "dry40"};
static const char *const PROGRAM_VI[NUM_PROGRAMS] = {
  "Giặt sấy nhanh 15'", "Giặt sấy thường 45'", "Giặt sấy kỹ 90'", "Chăn mền 120'", "Chỉ giặt 30'", "Chỉ sấy 40'"};

static const char *const INTENSITY_VI[4] = {"Vừa", "Nhẹ", "Vừa", "Mạnh"};

static const char *const FAULT_KEY[5] = {"NONE", "OVERHEAT", "FILL_TIMEOUT", "DRAIN_BLOCKED", "DOOR_OPEN"};
static const char *const FAULT_TEXT[5] = {
  "", "Quá nhiệt buồng sấy - đã ngắt điện trở", "Không cấp được nước - kiểm tra van/nguồn nước",
  "Không xả được nước - kiểm tra bơm/ống xả", "Cửa mở khi máy đang chạy"};

static const char *const METHOD_KEY[NUM_METHODS] = {
  "selectProgram", "addDetergent", "setDryTemp", "start", "pause", "resume", "stop", "reset", "openDoor",
  "closeDoor", "clearFault", "setIntensity", "setTimer", "cancelTimer", "simulateFault", "getState", "?"};
static const char *const CMD_LABEL[NUM_METHODS] = {
  "Chọn chế độ", "Đã đổ xà phòng", "Chỉnh nhiệt sấy", "Bắt đầu", "Tạm dừng", "Tiếp tục", "Dừng", "Reset",
  "Mở cửa", "Đóng cửa", "Xóa lỗi", "Cường độ", "Hẹn giờ", "Hủy hẹn giờ", "Giả lập lỗi", "Lấy trạng thái", "?"};

static const char *const DETERGENT_VI[4] = {
  "Xà phòng đang dùng cho mẻ này", "Đã đổ xà phòng", "CHƯA ĐỔ XÀ PHÒNG", "Không cần xà phòng"};

inline const char *injectName(int bit) {
  switch (bit) {
    case INJ_OVERHEAT: return "overheat"; case INJ_NO_WATER: return "no_water";
    case INJ_DRAIN_BLOCKED: return "drain_blocked"; case INJ_UNBALANCE: return "unbalance";
    case INJ_DOOR: return "door"; default: return "none";
  }
}
inline uint8_t injectFromName(const char *s) {
  if (!s || !*s || !strcmp(s, "none")) return 0;
  if (!strcmp(s, "overheat")) return INJ_OVERHEAT;
  if (!strcmp(s, "no_water")) return INJ_NO_WATER;
  if (!strcmp(s, "drain_blocked")) return INJ_DRAIN_BLOCKED;
  if (!strcmp(s, "unbalance")) return INJ_UNBALANCE;
  if (!strcmp(s, "door")) return INJ_DOOR;
  return 0xFF;
}
inline uint8_t programFromKey(const char *s) {
  if (!s) return NO_PROGRAM;
  for (uint8_t i = 0; i < NUM_PROGRAMS; i++) if (!strcmp(s, PROGRAM_KEY[i])) return i;
  return 0xFE;   // có ghi nhưng sai
}

// Thông báo lỗi khi lệnh bị từ chối (giống bản Python)
inline void errText(const WasherDryer &m, uint8_t err, char *out, size_t n, const char *extra = "") {
  switch (err) {
    case OK: snprintf(out, n, "OK"); break;
    case E_BAD_PROGRAM: snprintf(out, n, "Chương trình không hợp lệ: %s", extra); break;
    case E_BUSY: snprintf(out, n, "Máy đang chạy hoặc đang lỗi (%s)", STATE_KEY[m.state]); break;
    case E_DOOR_OPEN: snprintf(out, n, "Hãy đóng cửa trước khi chạy"); break;
    case E_NO_DETERGENT: snprintf(out, n, "Chưa đổ xà phòng - hãy đổ xà phòng rồi bấm 'Đã đổ xà phòng'"); break;
    case E_SELECT_BUSY: snprintf(out, n, "Chỉ chọn chế độ khi máy đang nghỉ"); break;
    case E_DETERGENT_RUNNING: snprintf(out, n, "Không mở ngăn xà phòng khi máy đang chạy"); break;
    case E_NO_DRY_STEP: snprintf(out, n, "Chế độ %s không có bước sấy", PROGRAM_VI[m.shownProgram()]); break;
    case E_BAD_VALUE: snprintf(out, n, "Giá trị không hợp lệ"); break;
    case E_DRY_RANGE: snprintf(out, n, "Nhiệt độ sấy phải trong khoảng %d-%d °C", (int)DRY_TEMP_MIN, (int)DRY_TEMP_MAX); break;
    case E_TIMER_BUSY: snprintf(out, n, "Chỉ hẹn giờ khi máy đang nghỉ"); break;
    case E_TIMER_RANGE: snprintf(out, n, "Số phút hẹn phải trong khoảng 1-%d", MAX_TIMER_MIN); break;
    case E_BAD_TIME: snprintf(out, n, "Giờ hẹn không hợp lệ (định dạng HH:MM)"); break;
    case E_NO_TIMER: snprintf(out, n, "Không có hẹn giờ"); break;
    case E_INTENSITY_RUNNING: snprintf(out, n, "Không đổi cường độ khi đang chạy"); break;
    case E_INTENSITY_RANGE: snprintf(out, n, "Mức cường độ phải là 1, 2 hoặc 3"); break;
    case E_PAUSE_STATE: snprintf(out, n, "Không thể tạm dừng ở trạng thái %s", STATE_KEY[m.state]); break;
    case E_PAUSE_RECOVERY: snprintf(out, n, "Đang xả nước/làm nguội an toàn, không thể tạm dừng"); break;
    case E_NOT_PAUSED: snprintf(out, n, "Máy không ở trạng thái tạm dừng"); break;
    case E_RESUME_DOOR: snprintf(out, n, "Hãy đóng cửa trước khi tiếp tục"); break;
    case E_STOP_FAULT: snprintf(out, n, "Đang lỗi - dùng Xóa lỗi hoặc Reset"); break;
    case E_RESET_DOOR: snprintf(out, n, "Hãy đóng cửa trước khi reset (máy cần xả nước/làm nguội)"); break;
    case E_DOOR_LOCKED: snprintf(out, n, "Cửa đang khóa (máy đang chạy / còn nước / còn nóng)"); break;
    case E_NO_FAULT: snprintf(out, n, "Không có lỗi"); break;
    case E_CLEAR_DOOR: snprintf(out, n, "Hãy đóng cửa trước khi xóa lỗi"); break;
    case E_BAD_FAULT: snprintf(out, n, "Loại lỗi không hợp lệ"); break;
    case E_NO_CLOCK: snprintf(out, n, "Chưa đồng bộ giờ (NTP) - chưa hẹn theo giờ được"); break;
    case E_UNKNOWN_METHOD: snprintf(out, n, "Không hỗ trợ method: %s", extra); break;
    default: snprintf(out, n, "Lỗi %d", err); break;
  }
}

// Sự kiện -> chữ (cmd_vi/cmd_msg dùng cho EV_CMD: tên nút kèm tham số, lý do từ chối)
inline void eventText(const WasherDryer &m, const Event &e, char *out, size_t n,
                      const char *cmd_vi = "", const char *cmd_msg = "") {
  char tmp[96];
  switch (e.code) {
    case EV_SELECT: snprintf(out, n, "Chọn %s - tổng %d phút", PROGRAM_VI[e.a], e.b); break;
    case EV_REMIND_DETERGENT: snprintf(out, n, "Nhắc: chưa đổ xà phòng"); break;
    case EV_DRY_SET: snprintf(out, n, "Đặt nhiệt độ sấy %d °C (thực tế %d °C với cường độ %s)", e.a, e.b,
                              INTENSITY_VI[m.intensity]); break;
    case EV_DETERGENT: snprintf(out, n, "Đã đổ xà phòng"); break;
    case EV_START: snprintf(out, n, "Bắt đầu %s (%d phút) - cường độ %s (%.1f kg)", PROGRAM_VI[e.a],
                            planMinutes((uint8_t)e.a), INTENSITY_VI[m.intensity], e.b / 10.0); break;
    case EV_TIMER_MIN: snprintf(out, n, "Hẹn giờ sau %d phút chạy %s", e.b, PROGRAM_VI[e.a]); break;
    case EV_TIMER_AT: snprintf(out, n, "Hẹn giờ lúc %02d:%02d chạy %s", e.b / 60, e.b % 60, PROGRAM_VI[e.a]); break;
    case EV_TIMER_CANCEL: snprintf(out, n, "Hủy hẹn giờ"); break;
    case EV_TIMER_FAIL: errText(m, (uint8_t)e.a, tmp, sizeof tmp); snprintf(out, n, "Hẹn giờ không chạy được: %s", tmp); break;
    case EV_INTENSITY: snprintf(out, n, "Cường độ: %s", INTENSITY_VI[e.a]); break;
    case EV_PAUSE: snprintf(out, n, "Tạm dừng"); break;
    case EV_RESUME: snprintf(out, n, "Tiếp tục"); break;
    case EV_STOP: snprintf(out, n, "Dừng chương trình"); break;
    case EV_RESET: snprintf(out, n, "Reset máy"); break;
    case EV_CLEAR_FAULT: snprintf(out, n, "Xóa lỗi %s", FAULT_KEY[e.a]); break;
    case EV_SIM_FAULT: snprintf(out, n, "Giả lập lỗi: %s", injectName(e.a)); break;
    case EV_SIM_OFF: snprintf(out, n, "Đã tắt giả lập lỗi"); break;
    case EV_DONE: snprintf(out, n, "Hoàn tất chương trình %s", PROGRAM_VI[e.a]); break;
    case EV_FAULT: snprintf(out, n, "LỖI %s: %s", FAULT_KEY[e.a], FAULT_TEXT[e.a]); break;
    case EV_UNBALANCE: snprintf(out, n, "Phát hiện lệch tải: giảm tốc độ vắt xuống 600 rpm"); break;
    case EV_CMD:
      if (e.b == OK) snprintf(out, n, "🔘 %s → ✔ thành công", cmd_vi);
      else snprintf(out, n, "🔘 %s → ✘ %s", cmd_vi, cmd_msg);
      break;
    default: snprintf(out, n, "Sự kiện %d", e.code); break;
  }
}

// Ngày/giờ từ số giây kể từ 1970 (giờ địa phương), không phụ thuộc thư viện C của từng nền tảng
inline void splitTime(uint32_t t, int &Y, int &Mo, int &D, int &h, int &mi, int &s) {
  uint32_t days = t / 86400UL, rem = t % 86400UL;
  h = rem / 3600; mi = (rem % 3600) / 60; s = rem % 60;
  int32_t z = (int32_t)days + 719468, era = z / 146097;
  uint32_t doe = (uint32_t)(z - era * 146097);
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  D = doy - (153 * mp + 2) / 5 + 1; Mo = mp < 10 ? mp + 3 : mp - 9; Y = (int)(yoe + era * 400) + (Mo <= 2);
}

}  // namespace wd
#endif
