#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
=====================================================================
  MÔ PHỎNG MÁY GIẶT SẤY THÔNG MINH  -  kết nối CoreIoT (ThingsBoard)
=====================================================================
Cách dùng nhanh:
  1. pip install paho-mqtt
  2. Dán Access Token của device trên CoreIoT vào ACCESS_TOKEN bên dưới
  3. python washer_dryer_sim.py            (điều khiển từ dashboard)
     python washer_dryer_sim.py --auto     (tự đổ xà phòng và chạy "Giặt sấy thường 45'" để demo)

Giao tiếp với CoreIoT (MQTT Device API của ThingsBoard):
  - Telemetry  : v1/devices/me/telemetry
  - Client attr: v1/devices/me/attributes
  - Shared attr: v1/devices/me/attributes (nhận cập nhật) + attributes/request|response
  - RPC        : v1/devices/me/rpc/request/+  ->  v1/devices/me/rpc/response/{id}

RPC hỗ trợ (gọi từ nút trên dashboard):
  selectProgram {"program": "quick15|normal45|full90|blanket120|wash30|dry40"}
                  -> chọn chế độ, dashboard hiện ngay tổng thời gian + các bước
  start {}  (chạy chế độ đã chọn)  hoặc  start {"program": "..."}
  setDryTemp {"value": 60} | {"delta": 5}   (chỉnh nhiệt độ sấy 40-80 °C; chọn chế độ khác sẽ về mặc định)
  addDetergent    (xác nhận đã đổ xà phòng - bắt buộc với chế độ có giặt)
  pause   resume   stop   reset
  openDoor   closeDoor   clearFault   getState
  setIntensity {"level": 1|2|3}                       (1 Nhẹ, 2 Vừa, 3 Mạnh)
  setTimer {"minutes": 60}                           (hẹn giờ chạy chế độ đã chọn, theo phút mô phỏng)
  setTimer {"at": "21:30", "program": "normal45"}    (hẹn giờ theo đồng hồ thực)
  cancelTimer
  simulateFault {"type": "overheat|no_water|drain_blocked|unbalance|door|none"}

Đèn LED trạng thái (telemetry led_mode):
  green_steady : xanh sáng đứng - sẵn sàng / đã reset / tạm dừng / hoàn tất / chờ hẹn giờ
  green_blink  : xanh nhấp nháy - máy đang chạy
  red_blink    : đỏ nhấp nháy   - có lỗi

Shared attributes (tùy chọn, tab Attributes > Shared của device):
  washTemp (°C), dryTemp (°C), spinSpeed (rpm), timeScale (giây mô phỏng / giây thực)
"""

import argparse
import collections
import datetime
import json
import math
import os
import random
import signal
import sys
import threading
import time

# ======================= CẤU HÌNH - CHỈ CẦN SỬA Ở ĐÂY =======================
ACCESS_TOKEN = ""
COREIOT_HOST = "app.coreiot.io"
COREIOT_PORT = 1883
TELEMETRY_INTERVAL_S = 2.0   # chu kỳ gửi telemetry (giây thực)
TIME_SCALE = 20.0            # 1 giây thực = 20 giây mô phỏng -> chế độ 45 phút chạy ~2,3 phút thực
FULL_SNAPSHOT_S = 30.0       # gửi đủ mọi trường mỗi 30 s; giữa các lần chỉ gửi trường đã thay đổi
# ===========================================================================

try:
    import paho.mqtt.client as mqtt
except ImportError:
    mqtt = None

AMBIENT_C = 28.0
DRUM_CAPACITY_L = 50.0
OVERHEAT_LIMIT_C = 85.0      # ngưỡng ngắt bảo vệ buồng sấy
DOOR_SAFE_TEMP_C = 50.0      # trên mức này cửa luôn khóa
VIBRATION_LIMIT = 8.0        # mm/s
MAX_TIMER_MIN = 24 * 60
TIME_SCALE_MIN, TIME_SCALE_MAX = 1.0, 200.0
MAX_REAL_DT_S = 2.0          # nếu vòng lặp bị treo/ngủ lâu, chỉ mô phỏng tối đa 2 s thực mỗi vòng
MAX_PENDING_EVENTS = 100     # giới hạn hàng đợi sự kiện khi mất mạng

# Mỗi chế độ = danh sách bước (trạng thái, số phút). Tổng số phút chính là thời gian chạy.
PROGRAMS = {
    "quick15": {"name": "Giặt sấy nhanh 15'", "wash_temp": 30, "dry_temp": 75, "spin": 800, "plan": [
        ("FILLING", 1), ("WASHING", 4), ("DRAINING", 1), ("SPINNING", 2), ("DRYING", 6), ("COOLING", 1)]},
    "normal45": {"name": "Giặt sấy thường 45'", "wash_temp": 40, "dry_temp": 70, "spin": 1000, "plan": [
        ("FILLING", 2), ("WASHING", 12), ("DRAINING", 1), ("FILLING", 2), ("RINSING", 4), ("DRAINING", 1),
        ("SPINNING", 4), ("DRYING", 16), ("COOLING", 3)]},
    "full90": {"name": "Giặt sấy kỹ 90'", "wash_temp": 40, "dry_temp": 65, "spin": 1200, "plan": [
        ("FILLING", 2), ("WASHING", 25), ("DRAINING", 2), ("FILLING", 2), ("RINSING", 5), ("DRAINING", 2),
        ("FILLING", 2), ("RINSING", 5), ("DRAINING", 2), ("SPINNING", 6), ("DRYING", 33), ("COOLING", 4)]},
    "blanket120": {"name": "Chăn mền 120'", "wash_temp": 40, "dry_temp": 60, "spin": 800, "plan": [
        ("FILLING", 3), ("WASHING", 35), ("DRAINING", 2), ("FILLING", 3), ("RINSING", 6), ("DRAINING", 2),
        ("FILLING", 3), ("RINSING", 6), ("DRAINING", 2), ("SPINNING", 8), ("DRYING", 45), ("COOLING", 5)]},
    "wash30": {"name": "Chỉ giặt 30'", "wash_temp": 40, "dry_temp": None, "spin": 1000, "plan": [
        ("FILLING", 2), ("WASHING", 12), ("DRAINING", 1), ("FILLING", 2), ("RINSING", 5), ("DRAINING", 1),
        ("SPINNING", 7)]},
    "dry40": {"name": "Chỉ sấy 40'", "wash_temp": 0, "dry_temp": 70, "spin": 0, "plan": [("DRYING", 36), ("COOLING", 4)]},
}
DEFAULT_PROGRAM = "normal45"
FILL_TARGET = {"WASHING": 60.0, "RINSING": 55.0}   # % mực nước cho bước ngay sau FILLING
DRY_TARGET_MOISTURE = 3.0
COOL_DONE_C = 45.0                    # làm nguội tới nhiệt độ này
DRY_TEMP_MIN, DRY_TEMP_MAX = 40, 80   # dải nhiệt độ sấy cho phép, luôn dưới ngưỡng quá nhiệt 85 °C
STEP_LABEL = {"FILLING": "Cấp nước", "WASHING": "Giặt", "DRAINING": "Xả", "RINSING": "Giũ",
              "SPINNING": "Vắt khô", "DRYING": "Sấy", "COOLING": "Làm nguội"}


def needs_detergent(program):
    return any(st == "WASHING" for st, _ in PROGRAMS[program]["plan"])


def plan_minutes(program):
    return sum(m for _, m in PROGRAMS[program]["plan"])


# Mức cường độ: tốc độ đảo, hệ số tốc độ vắt, bù nhiệt sấy (không đổi thời lượng chế độ)
INTENSITY = {
    1: {"name": "Nhẹ",  "tumble": 35, "spin_k": 0.75, "dry_dt": -10},
    2: {"name": "Vừa",  "tumble": 50, "spin_k": 1.0,  "dry_dt": 0},
    3: {"name": "Mạnh", "tumble": 65, "spin_k": 1.0,  "dry_dt": 5},
}

# Mã trạng thái (dùng cho biểu đồ / thanh giai đoạn) + nhãn tiếng Việt
STATES = {
    "IDLE":     (0, "Sẵn sàng"),
    "FILLING":  (1, "Cấp nước"),
    "WASHING":  (2, "Đang giặt"),
    "DRAINING": (3, "Xả nước"),
    "RINSING":  (4, "Đang giũ"),
    "SPINNING": (5, "Đang vắt"),
    "DRYING":   (6, "Đang sấy"),
    "COOLING":  (7, "Làm nguội"),
    "DONE":     (8, "Hoàn tất"),
    "PAUSED":   (9, "Tạm dừng"),
    "FAULT":    (10, "LỖI"),
    "WAITING":  (11, "Chờ hẹn giờ"),
}
RUNNING_STATES = ("FILLING", "WASHING", "DRAINING", "RINSING", "SPINNING", "DRYING", "COOLING")
ACTIVE_STATES = RUNNING_STATES + ("PAUSED",)        # đang trong một mẻ (khóa cửa, khóa cài đặt)
IDLE_STATES = ("IDLE", "DONE", "WAITING")

FAULT_TEXT = {
    "OVERHEAT":      "Quá nhiệt buồng sấy - đã ngắt điện trở",
    "FILL_TIMEOUT":  "Không cấp được nước - kiểm tra van/nguồn nước",
    "DRAIN_BLOCKED": "Không xả được nước - kiểm tra bơm/ống xả",
    "DOOR_OPEN":     "Cửa mở khi máy đang chạy",
}
# Tên nút tiếng Việt cho nhật ký lệnh (console + bảng thông báo)
CMD_LABEL = {
    "selectProgram": "Chọn chế độ", "addDetergent": "Đã đổ xà phòng", "setDryTemp": "Chỉnh nhiệt sấy",
    "start": "Bắt đầu", "pause": "Tạm dừng", "resume": "Tiếp tục", "stop": "Dừng", "reset": "Reset",
    "openDoor": "Mở cửa", "closeDoor": "Đóng cửa", "clearFault": "Xóa lỗi", "setIntensity": "Cường độ",
    "setTimer": "Hẹn giờ", "cancelTimer": "Hủy hẹn giờ", "simulateFault": "Giả lập lỗi",
    "getState": "Lấy trạng thái",
}
FAULT_TYPES = ("overheat", "no_water", "drain_blocked", "unbalance", "door")

# Thời lượng (giây mô phỏng) của các bước an toàn sau Dừng/Reset/Xóa lỗi (không có trong kế hoạch)
RECOVERY_S = {"DRAINING": 180, "COOLING": 300}


class WasherDryer:
    """Mô hình máy giặt sấy: máy trạng thái (FSM) + mô hình vật lý đơn giản."""

    def __init__(self, clock=None):
        self.lock = threading.RLock()
        self.clock = clock or datetime.datetime.now   # RTC của thiết bị
        self.time_scale = TIME_SCALE
        self.cfg_wash_temp = None   # ghi đè từ shared attribute
        self.cfg_dry_temp = None    # None = dùng nhiệt độ sấy của chế độ
        self.user_dry_temp = None   # người dùng chỉnh trên dashboard (ưu tiên cao nhất)
        self.cfg_spin = None
        self.intensity = 2
        self.injected = set()       # lỗi đang được giả lập
        self.events = collections.deque(maxlen=MAX_PENDING_EVENTS)   # sự kiện chờ gửi lên server
        self.energy_kwh = 0.0
        self.water_used_l = 0.0
        self.door_open = False
        self.cmd_count = 0                # số lệnh đã nhận từ dashboard
        self.last_cmd = {"vi": "Chưa có lệnh", "result": "", "ok": True, "time": "--:--:--"}
        self.selected = DEFAULT_PROGRAM   # chế độ đang chọn trên bảng điều khiển
        self.detergent = False            # đã đổ xà phòng chưa
        self._reset_cycle()

    # ------------------------------------------------------------------ setup
    def _reset_cycle(self):
        """Đưa toàn bộ biến chu trình về trạng thái ban đầu (giữ công tơ điện/nước, cửa)."""
        self.state = "IDLE"
        self.paused_from = None
        self.program_key = None
        self.steps = []
        self.step_idx = 0
        self.step_t = 0.0
        self.total_t = 0.0
        self.recovering = False
        self.water_level = 0.0      # % (100% = 50 L)
        self.water_temp = AMBIENT_C
        self.drum_temp = AMBIENT_C
        self.humidity = 55.0        # % RH không khí trong lồng
        self.cloth_moisture = 0.0   # % độ ẩm vải
        self.motor_rpm = 0.0
        self.vibration = 0.0
        self.heater = False
        self.fan = False
        self.pump = False
        self.inlet_valve = False
        self.door_locked = False
        self.power_w = 0.0
        self.fault_code = ""
        self.spin_limited = False
        self.load_kg = 0.0
        self.timer_left_s = 0.0
        self.timer_at = None        # datetime khởi động theo giờ thực
        self.timer_program = None
        self._last_heater = False
        self._dry_rate = 0.0
        self._cool_rate = 0.0

    # ------------------------------------------------------------- commands
    def _build_steps(self, program):
        p = PROGRAMS[program]
        steps = []
        for i, (st, minutes) in enumerate(p["plan"]):
            prm = {"dur": minutes * 60.0}
            if st == "FILLING":
                nxt = p["plan"][i + 1][0] if i + 1 < len(p["plan"]) else "WASHING"
                prm["target"] = FILL_TARGET.get(nxt, 55.0)
            elif st == "SPINNING":
                prm["rpm"] = p["spin"] * INTENSITY[self.intensity]["spin_k"]
            steps.append((st, prm))
        return steps

    def _check_can_start(self, program):
        if program not in PROGRAMS:
            return "Chương trình không hợp lệ: %s" % program
        if self.door_open:
            return "Hãy đóng cửa trước khi chạy"
        if needs_detergent(program) and not self.detergent:
            return "Chưa đổ xà phòng - hãy đổ xà phòng rồi bấm 'Đã đổ xà phòng'"
        return None

    def select_program(self, program):
        with self.lock:
            if program not in PROGRAMS:
                return False, "Chương trình không hợp lệ: %s" % program
            if self.state not in ("IDLE", "DONE"):
                return False, "Chỉ chọn chế độ khi máy đang nghỉ"
            self.selected = program
            if self.state == "DONE":           # mẻ cũ đã xong -> bảng điều khiển chuyển sang chế độ mới
                self.state, self.program_key = "IDLE", None
            self.user_dry_temp = None   # chọn chế độ mới -> về nhiệt độ sấy mặc định của chế độ
            self._event("Chọn %s - tổng %d phút" % (PROGRAMS[program]["name"], plan_minutes(program)))
            if needs_detergent(program) and not self.detergent:
                self._event("Nhắc: chưa đổ xà phòng")
            return True, "OK"

    def set_dry_temp(self, value=None, delta=None):
        """Chỉnh nhiệt độ sấy; cho phép cả khi đang sấy (bộ điều khiển bám theo ngay)."""
        with self.lock:
            prog = self._shown_program()
            base = self._dry_base(prog)
            if base is None:
                return False, "Chế độ %s không có bước sấy" % PROGRAMS[prog]["name"]
            try:
                new = float(value) if value is not None else base + float(delta)
            except (ValueError, TypeError):
                return False, "Nhiệt độ sấy không hợp lệ"
            if not DRY_TEMP_MIN <= new <= DRY_TEMP_MAX:
                return False, "Nhiệt độ sấy phải trong khoảng %d-%d °C" % (DRY_TEMP_MIN, DRY_TEMP_MAX)
            self.user_dry_temp = new
            self._event("Đặt nhiệt độ sấy %d °C (thực tế %d °C với cường độ %s)"
                        % (new, self._dry_temp(prog), INTENSITY[self.intensity]["name"]))
            return True, "OK"

    def add_detergent(self):
        with self.lock:
            if self.state in RUNNING_STATES:
                return False, "Không mở ngăn xà phòng khi máy đang chạy"
            self.detergent = True
            self._event("Đã đổ xà phòng")
            return True, "OK"

    def start(self, program=None):
        with self.lock:
            program = program or self.selected
            if self.state not in IDLE_STATES:
                return False, "Máy đang chạy hoặc đang lỗi (%s)" % self.state
            err = self._check_can_start(program)
            if err:
                return False, err
            self._reset_cycle()
            self.selected = self.program_key = program
            if needs_detergent(program):
                self.detergent = False   # xà phòng được dùng hết trong mẻ này
            self.steps = self._build_steps(program)
            self.load_kg = round(random.uniform(4.0, 7.0), 1)
            self.cloth_moisture = 60.0 if self.steps[0][0] == "DRYING" else 10.0
            self._enter_step(0)
            self._event("Bắt đầu %s (%d phút) - cường độ %s (%.1f kg)"
                        % (PROGRAMS[program]["name"], plan_minutes(program),
                           INTENSITY[self.intensity]["name"], self.load_kg))
            return True, "OK"

    def set_timer(self, program=None, minutes=None, at=None):
        """Hẹn giờ khởi động: sau `minutes` phút mô phỏng, hoặc lúc `at` ("HH:MM") theo đồng hồ thực."""
        with self.lock:
            program = program or self.selected
            if self.state not in IDLE_STATES:
                return False, "Chỉ hẹn giờ khi máy đang nghỉ"
            err = self._check_can_start(program)
            if err:
                return False, err
            if at:
                try:
                    hh, mm = (int(x) for x in str(at).split(":"))
                    now = self.clock()
                    target = now.replace(hour=hh, minute=mm, second=0, microsecond=0)
                except (ValueError, TypeError):
                    return False, "Giờ hẹn không hợp lệ (định dạng HH:MM)"
                if target <= now:
                    target += datetime.timedelta(days=1)
                self.timer_at, self.timer_left_s = target, 0.0
                desc = "lúc %s" % target.strftime("%H:%M")
            else:
                try:
                    minutes = float(minutes)
                except (ValueError, TypeError):
                    return False, "Số phút hẹn không hợp lệ"
                if not 1 <= minutes <= MAX_TIMER_MIN:
                    return False, "Số phút hẹn phải trong khoảng 1-%d" % MAX_TIMER_MIN
                self.timer_at, self.timer_left_s = None, minutes * 60.0
                desc = "sau %d phút" % minutes
            self.state = "WAITING"
            self.timer_program = self.selected = program
            self._event("Hẹn giờ %s chạy %s" % (desc, PROGRAMS[program]["name"]))
            return True, "OK"

    def cancel_timer(self):
        with self.lock:
            if self.state != "WAITING":
                return False, "Không có hẹn giờ"
            self.state = "IDLE"
            self.timer_left_s, self.timer_at, self.timer_program = 0.0, None, None
            self._event("Hủy hẹn giờ")
            return True, "OK"

    def set_intensity(self, level):
        with self.lock:
            try:
                level = int(level)
            except (ValueError, TypeError):
                return False, "Mức cường độ phải là 1, 2 hoặc 3"
            if level not in INTENSITY:
                return False, "Mức cường độ phải là 1, 2 hoặc 3"
            if self.state in ACTIVE_STATES:
                return False, "Không đổi cường độ khi đang chạy"
            self.intensity = level
            self._event("Cường độ: %s" % INTENSITY[level]["name"])
            return True, "OK"

    def pause(self):
        with self.lock:
            if self.state not in RUNNING_STATES:
                return False, "Không thể tạm dừng ở trạng thái %s" % self.state
            if self.recovering:
                return False, "Đang xả nước/làm nguội an toàn, không thể tạm dừng"
            self.paused_from = self.state
            self.state = "PAUSED"
            self._event("Tạm dừng")
            return True, "OK"

    def resume(self):
        with self.lock:
            if self.state != "PAUSED":
                return False, "Máy không ở trạng thái tạm dừng"
            if self.door_open:
                return False, "Hãy đóng cửa trước khi tiếp tục"
            self.state, self.paused_from = self.paused_from, None
            self._event("Tiếp tục")
            return True, "OK"

    def stop(self):
        with self.lock:
            if self.state == "WAITING":
                return self.cancel_timer()
            if self.state in ("IDLE", "DONE"):
                return True, "OK"
            if self.state == "FAULT":
                return False, "Đang lỗi - dùng Xóa lỗi hoặc Reset"
            self._event("Dừng chương trình")
            self._start_recovery()
            return True, "OK"

    def reset(self):
        """Reset: hủy mọi thứ, xóa lỗi, xả nước/làm nguội an toàn rồi về IDLE (LED xanh đứng)."""
        with self.lock:
            if self.state in IDLE_STATES:
                self.injected.clear()
                self._reset_cycle()
            else:
                if self.door_open:
                    return False, "Hãy đóng cửa trước khi reset (máy cần xả nước/làm nguội)"
                self.injected.clear()
                self.fault_code = ""
                self._start_recovery()
            self._event("Reset máy")
            return True, "OK"

    def open_door(self):
        with self.lock:
            if self.door_locked:
                return False, "Cửa đang khóa (máy đang chạy / còn nước / còn nóng)"
            self.door_open = True
            return True, "OK"

    def close_door(self):
        with self.lock:
            self.door_open = False
            self.injected.discard("door")
            return True, "OK"

    def clear_fault(self):
        with self.lock:
            if self.state != "FAULT":
                return False, "Không có lỗi"
            if self.door_open:
                return False, "Hãy đóng cửa trước khi xóa lỗi"
            self.injected.clear()
            self._event("Xóa lỗi %s" % self.fault_code)
            self.fault_code = ""
            self._start_recovery()
            return True, "OK"

    def simulate_fault(self, ftype):
        with self.lock:
            if ftype in (None, "", "none"):
                self.injected.clear()
                return True, "Đã tắt giả lập lỗi"
            if ftype not in FAULT_TYPES:
                return False, "Loại lỗi không hợp lệ"
            self.injected.add(ftype)
            if ftype == "door":
                self.door_open = True
            self._event("Giả lập lỗi: %s" % ftype)
            return True, "OK"

    def _start_recovery(self):
        """Sau khi dừng / xóa lỗi: xả hết nước, làm nguội rồi mới về IDLE."""
        self.steps = []
        if self.water_level > 0.5:
            self.steps.append(("DRAINING", {"dur": RECOVERY_S["DRAINING"]}))
        if self.drum_temp > DOOR_SAFE_TEMP_C:
            self.steps.append(("COOLING", {"dur": RECOVERY_S["COOLING"]}))
        self.paused_from = None
        self.recovering = True
        if self.steps:
            self._enter_step(0)
        else:
            self._finish()

    # ------------------------------------------------------------ FSM logic
    def _enter_step(self, idx):
        self.step_idx = idx
        self.step_t = 0.0
        self.state, p = self.steps[idx]
        # Tính tốc độ sấy / làm nguội để bước kết thúc đúng thời lượng
        self._dry_rate = self._cool_rate = 0.0
        if self.state == "DRYING" and self.cloth_moisture > DRY_TARGET_MOISTURE:
            self._dry_rate = math.log(self.cloth_moisture / DRY_TARGET_MOISTURE) / p["dur"]
        if self.state == "COOLING" and self.drum_temp > COOL_DONE_C:
            self._cool_rate = math.log((self.drum_temp - AMBIENT_C) / (COOL_DONE_C - 1 - AMBIENT_C)) / p["dur"]

    def _next_step(self):
        if self.step_idx + 1 < len(self.steps):
            self._enter_step(self.step_idx + 1)
        else:
            self._finish()

    def _finish(self):
        to_idle = self.recovering
        self.recovering = False
        self.state = "IDLE" if to_idle else "DONE"
        if not to_idle:
            self._event("Hoàn tất chương trình %s" % PROGRAMS[self.program_key]["name"])

    def _fault(self, code):
        self.fault_code = code
        self.state = "FAULT"
        self.recovering = False
        self.heater = self.inlet_valve = False
        self._event("LỖI %s: %s" % (code, FAULT_TEXT[code]))

    def _event(self, msg):
        self.events.append(msg)
        print("[EVENT]", msg)

    def _dry_temp(self, program=None):
        """Nhiệt độ sấy đặt (°C) = của chế độ (hoặc shared attribute dryTemp) + bù theo cường độ, giới hạn 40-80."""
        base = self._dry_base(program)
        if base is None:
            return None
        return max(DRY_TEMP_MIN, min(DRY_TEMP_MAX, base + INTENSITY[self.intensity]["dry_dt"]))

    def _dry_base(self, program=None):
        """Nhiệt độ sấy trước khi bù cường độ: người dùng chỉnh > shared attribute > mặc định của chế độ."""
        default = PROGRAMS[program or self.program_key or self.selected]["dry_temp"]
        if default is None:
            return None
        for v in (self.user_dry_temp, self.cfg_dry_temp):
            if v is not None:
                return v
        return default

    def _wash_temp(self, program):
        if not needs_detergent(program):          # không có bước giặt
            return None
        return self.cfg_wash_temp if self.cfg_wash_temp is not None else PROGRAMS[program]["wash_temp"]

    # --------------------------------------------------------- simulation
    def tick(self, dt):
        """Tiến mô hình thêm dt giây mô phỏng (chia nhỏ bước 1 s)."""
        with self.lock:
            while dt > 0:
                h = min(1.0, dt)
                self._step(h)
                dt -= h

    def _check_timer(self, h):
        due = (self.timer_at is not None and self.clock() >= self.timer_at) or \
              (self.timer_at is None and self.timer_left_s - h <= 0)
        self.timer_left_s = max(0.0, self.timer_left_s - h)
        if due:
            prog = self.timer_program
            ok, msg = self.start(prog)
            if not ok:
                self.state = "IDLE"
                self.timer_left_s, self.timer_at, self.timer_program = 0.0, None, None
                self._event("Hẹn giờ không chạy được: %s" % msg)

    def _step(self, h):
        if self.state == "WAITING":
            self._check_timer(h)

        st = self.state
        self.heater = self.fan = self.pump = self.inlet_valve = False
        target_rpm = 0.0
        evap = 0.0

        # An toàn: cửa mở khi đang chạy -> lỗi
        if self.door_open and st in RUNNING_STATES:
            self._fault("DOOR_OPEN")
            st = self.state

        if st in RUNNING_STATES:
            self.step_t += h
            self.total_t += h
            p = self.steps[self.step_idx][1]
            tumble = INTENSITY[self.intensity]["tumble"]

            if st == "FILLING":
                rate = p["target"] / (0.8 * p["dur"])   # đầy sau 80% thời lượng bước
                if "no_water" not in self.injected and self.water_level < p["target"]:
                    self.inlet_valve = True
                    new_level = min(p["target"], self.water_level + rate * h)
                    self.water_temp = (self.water_temp * self.water_level
                                       + AMBIENT_C * (new_level - self.water_level)) / new_level
                    self.water_used_l += (new_level - self.water_level) / 100 * DRUM_CAPACITY_L
                    self.water_level = new_level
                    self.cloth_moisture = min(100.0, self.cloth_moisture + 1.5 * h)
                if self.step_t >= p["dur"]:
                    if self.water_level >= p["target"]:
                        self._next_step()
                    else:
                        self._fault("FILL_TIMEOUT")

            elif st in ("WASHING", "RINSING"):
                target_rpm = tumble if (self.step_t % 15) < 12 else 0.0   # quay 12 s, nghỉ 3 s
                if st == "WASHING":
                    wt = self._wash_temp(self.program_key)
                    # ON/OFF có trễ ±0.5 °C; chỉ đốt khi có đủ nước (chống đốt khô)
                    if self.water_level > 20 and (self.water_temp < wt - 0.5
                                                  or (self._last_heater and self.water_temp < wt + 0.5)):
                        self.heater = True
                if self.step_t >= p["dur"]:
                    self._next_step()

            elif st == "DRAINING":
                if "drain_blocked" not in self.injected and self.water_level > 0:
                    self.pump = True
                    rate = max(0.8, 60.0 / (0.8 * p["dur"]))   # cạn sau tối đa 80% thời lượng bước
                    self.water_level = max(0.0, self.water_level - rate * h)
                # bước an toàn kết thúc ngay khi cạn; bước trong kế hoạch chạy đủ giờ
                if self.step_t >= p["dur"] or (self.recovering and self.water_level <= 0.0):
                    if self.water_level <= 0.0:
                        self._next_step()
                    else:
                        self._fault("DRAIN_BLOCKED")

            elif st == "SPINNING":
                spin = self.cfg_spin or p["rpm"]
                if self.spin_limited:
                    spin = min(spin, 600)
                target_rpm = spin if self.step_t > 20 else tumble
                self.pump = True
                floor = 100.0 - min(self.motor_rpm, 1400) / 1400 * 50.0
                if self.cloth_moisture > floor:
                    self.cloth_moisture -= (self.cloth_moisture - floor) * 0.01 * h
                if self.step_t >= p["dur"]:
                    self._next_step()

            elif st == "DRYING":
                target_rpm = tumble
                self.fan = True
                set_t = self._dry_temp()
                if "overheat" in self.injected:
                    self.heater = True   # giả lập rơ-le điện trở bị dính
                elif self.drum_temp < set_t - 2 or (self._last_heater and self.drum_temp < set_t + 2):
                    self.heater = True
                evap = self._dry_rate * self.cloth_moisture
                self.cloth_moisture = max(DRY_TARGET_MOISTURE, self.cloth_moisture - evap * h)
                if self.step_t >= p["dur"]:
                    self._next_step()

            elif st == "COOLING":
                target_rpm = 30.0
                self.fan = True
                if self.step_t >= p["dur"] or (self.recovering and self.drum_temp <= COOL_DONE_C):
                    self._next_step()

        # ---- động cơ: tăng/giảm tốc có giới hạn (dừng hẳn khi không chạy)
        accel = 25.0 * h
        if self.motor_rpm < target_rpm:
            self.motor_rpm = min(target_rpm, self.motor_rpm + accel)
        else:
            self.motor_rpm = max(target_rpm, self.motor_rpm - 2 * accel)

        # ---- rung: tỉ lệ tốc độ, tăng mạnh khi lệch tải
        unbalance = 4.0 if "unbalance" in self.injected else 1.0
        self.vibration = (max(0.0, self.motor_rpm / 1000.0 * 2.5 * unbalance + random.gauss(0, 0.15))
                          if self.motor_rpm > 0 else 0.0)
        if self.state == "SPINNING" and self.vibration > VIBRATION_LIMIT and not self.spin_limited:
            self.spin_limited = True
            self._event("Phát hiện lệch tải: giảm tốc độ vắt xuống 600 rpm")

        # ---- nhiệt nước
        water_kg = self.water_level / 100 * DRUM_CAPACITY_L
        if water_kg > 0.5:
            heat = 2000.0 / (4186.0 * water_kg) if self.heater and self.state == "WASHING" else 0.0
            self.water_temp += (heat - 0.0008 * (self.water_temp - AMBIENT_C)) * h
        else:
            self.water_temp += -0.01 * (self.water_temp - AMBIENT_C) * h

        # ---- nhiệt buồng sấy (không khí trong lồng)
        if self.state == "DRYING":
            # điện trở 1,8 kW làm nóng khoảng 0,3 °C/s; hơi nước bốc ra lấy bớt nhiệt
            gain = (0.4 if "overheat" in self.injected else 0.3) if self.heater else 0.0
            self.drum_temp += (gain - 0.002 * (self.drum_temp - AMBIENT_C) - 0.1 * evap) * h
        elif self.fan:   # COOLING
            self.drum_temp += -max(self._cool_rate, 0.006) * (self.drum_temp - AMBIENT_C) * h
        elif water_kg > 0.5:
            self.drum_temp += 0.05 * (self.water_temp - self.drum_temp) * h
        else:
            self.drum_temp += -0.003 * (self.drum_temp - AMBIENT_C) * h

        if self.drum_temp > OVERHEAT_LIMIT_C and self.state != "FAULT":
            self.heater = False
            self._fault("OVERHEAT")

        # ---- độ ẩm không khí trong lồng
        if self.water_level > 0.5:
            h_target = 95.0
        elif self.state == "DRYING":
            h_target = min(98.0, 35.0 + evap * 450.0)
        else:
            h_target = 55.0
        self.humidity += (h_target - self.humidity) * 0.02 * h

        # ---- công suất & điện năng
        p_w = 0.0
        if self.heater:
            p_w += 2000.0 if self.state == "WASHING" else 1800.0
        if self.motor_rpm > 0:
            p_w += 80.0 + self.motor_rpm * 0.35
        p_w += 60.0 if self.fan else 0.0
        p_w += 40.0 if self.pump else 0.0
        self.power_w = p_w
        self.energy_kwh += p_w * h / 3.6e6

        # ---- khóa cửa: đang chạy / tạm dừng / còn nước / còn nóng / lồng còn quay
        self.door_locked = (self.state in ACTIVE_STATES or self.water_level > 0.5
                            or self.drum_temp > DOOR_SAFE_TEMP_C or self.motor_rpm > 0)
        self._last_heater = self.heater

    # ----------------------------------------------------------- reporting
    def led_mode(self):
        if self.state == "FAULT":
            return "red_blink"
        if self.state in RUNNING_STATES:
            return "green_blink"
        return "green_steady"

    def remaining_s(self):
        if self.state not in ACTIVE_STATES:
            return 0.0
        rem = 0.0
        for i in range(self.step_idx, len(self.steps)):
            dur = self.steps[i][1]["dur"]
            rem += max(0.0, dur - self.step_t) if i == self.step_idx else dur
        return rem

    def timer_text(self):
        if self.state != "WAITING":
            return "Không hẹn giờ"
        if self.timer_at is not None:
            return "Chạy lúc %s" % self.timer_at.strftime("%H:%M")
        return "Còn %d phút" % math.ceil(self.timer_left_s / 60.0)

    def _shown_program(self):
        """Chế độ hiển thị trên bảng điều khiển: mẻ đang chạy/vừa xong/đang lỗi, nếu không thì chế độ đang chọn."""
        if self.program_key and self.state in ACTIVE_STATES + ("DONE", "FAULT"):
            return self.program_key
        return self.selected

    def _alarm_text(self, shown_prog):
        warns = []
        if self.spin_limited:
            warns.append("Lệch tải - đã giảm tốc vắt")
        if self.state == "FAULT":
            warns.append(FAULT_TEXT[self.fault_code])
        if self.state in IDLE_STATES and needs_detergent(shown_prog) and not self.detergent:
            warns.append("Chưa đổ xà phòng")
        return "; ".join(warns)

    def _detergent_status(self, shown_prog):
        if self.state in ACTIVE_STATES + ("FAULT",) and self.program_key and needs_detergent(self.program_key):
            return True, "Xà phòng đang dùng cho mẻ này"
        if self.detergent:
            return True, "Đã đổ xà phòng"
        if needs_detergent(shown_prog):
            return False, "CHƯA ĐỔ XÀ PHÒNG"
        return True, "Không cần xà phòng"

    def telemetry(self):
        with self.lock:
            st = self.state
            rem = self.remaining_s()
            if st == "DONE":
                progress = 100.0
            elif self.total_t == 0 or st in ("IDLE", "WAITING"):
                progress = 0.0
            else:
                progress = 100.0 * self.total_t / (self.total_t + rem)
            # giai đoạn hiển thị trên thanh: khi tạm dừng / lỗi vẫn giữ giai đoạn đang dở
            if st == "PAUSED":
                shown = self.paused_from
            elif st == "FAULT" and self.steps:
                shown = self.steps[self.step_idx][0]
            else:
                shown = st
            now = self.clock()
            shown_prog = self._shown_program()
            alarm = self._alarm_text(shown_prog)
            detergent_ok, detergent_vi = self._detergent_status(shown_prog)
            dry_t = self._dry_temp(shown_prog)
            wash_t = self._wash_temp(shown_prog)
            return {
                "state": st,
                "state_vi": STATES[st][1] + (" (%s)" % STATES[self.paused_from][1] if st == "PAUSED" else ""),
                "state_code": STATES[st][0],
                "phase_code": STATES[shown][0],
                "program": PROGRAMS[self.program_key]["name"] if self.program_key else "-",
                "led_mode": self.led_mode(),
                "intensity": self.intensity,
                "intensity_vi": INTENSITY[self.intensity]["name"],
                "motor_load": round(min(self.motor_rpm, 1400) / 14.0, 1),
                "rtc_time": now.strftime("%H:%M:%S"),
                "rtc_date": now.strftime("%d/%m/%Y"),
                "timer_text": self.timer_text(),
                "water_level": round(self.water_level, 1),
                "water_temp": round(self.water_temp, 1),
                "drum_temp": round(self.drum_temp, 1),
                "humidity": round(self.humidity, 1),
                "cloth_moisture": round(self.cloth_moisture, 1),
                "motor_rpm": int(round(self.motor_rpm)),
                "vibration": round(self.vibration, 2),
                "heater": self.heater,
                "fan": self.fan,
                "pump": self.pump,
                "inlet_valve": self.inlet_valve,
                "door_open": self.door_open,
                "door_locked": self.door_locked,
                "power_w": int(round(self.power_w)),
                "energy_kwh": round(self.energy_kwh, 3),
                "water_used_l": round(self.water_used_l, 1),
                "load_kg": self.load_kg,
                "progress": round(progress, 1),
                "remaining_min": round(rem / 60.0, 1),
                "fault_code": self.fault_code or "NONE",
                "alarm": alarm or "Bình thường",
                "alarm_level": 2 if st == "FAULT" else (1 if alarm else 0),
                "detergent_ok": detergent_ok,
                "detergent_vi": detergent_vi,
                "plan_program": PROGRAMS[shown_prog]["name"],
                "plan_total_min": plan_minutes(shown_prog),
                "plan_dry_temp": dry_t or 0,
                "plan_dry_temp_vi": "%d °C" % dry_t if dry_t else "Không sấy",
                "plan_dry_temp_src": ("Người dùng chỉnh" if self.user_dry_temp is not None else "Mặc định chế độ")
                if dry_t else "",
                "plan_wash_temp_vi": "%d °C" % wash_t if wash_t else "Không giặt",
                "plan_html": self.plan_html(shown_prog),
                "last_cmd_vi": self.last_cmd["vi"],
                "last_cmd_result": self.last_cmd["result"],
                "last_cmd_ok": self.last_cmd["ok"],
                "last_cmd_time": self.last_cmd["time"],
                "cmd_count": self.cmd_count,
            }

    def plan_html(self, program):
        """Danh sách các bước của chế độ (dạng thẻ HTML) để dashboard hiển thị; bước hiện tại được tô sáng."""
        in_cycle = self.program_key == program and not self.recovering
        if in_cycle and self.state == "DONE":
            cur = len(PROGRAMS[program]["plan"])          # tất cả đã xong
        elif in_cycle and self.state in ACTIVE_STATES + ("FAULT",):
            cur = self.step_idx
        else:
            cur = -1                                      # chưa chạy: tất cả đang chờ
        chips = []
        for i, (st, minutes) in enumerate(PROGRAMS[program]["plan"]):
            cls = "todo" if cur < 0 or i > cur else ("done" if i < cur else "cur")
            chips.append("<span class='c %s'>%s %d'</span>" % (cls, STEP_LABEL[st], minutes))
        return "".join(chips)

    def apply_shared(self, attrs):
        """Áp dụng shared attributes; giá trị sai kiểu bị bỏ qua, giá trị ngoài dải bị kẹp."""
        limits = {"washTemp": (20.0, 90.0), "dryTemp": (DRY_TEMP_MIN, DRY_TEMP_MAX),
                  "spinSpeed": (400.0, 1400.0), "timeScale": (TIME_SCALE_MIN, TIME_SCALE_MAX)}
        with self.lock:
            for k, (lo, hi) in limits.items():
                if k not in attrs:
                    continue
                try:
                    v = max(lo, min(hi, float(attrs[k])))
                except (ValueError, TypeError):
                    print("[ATTR] bỏ qua %s=%r (không phải số)" % (k, attrs[k]))
                    continue
                if k == "washTemp":
                    self.cfg_wash_temp = v
                elif k == "dryTemp":
                    self.cfg_dry_temp = v
                elif k == "spinSpeed":
                    self.cfg_spin = v
                else:
                    self.time_scale = v
                print("[ATTR] %s = %s" % (k, v))

    def pop_events(self):
        with self.lock:
            ev = list(self.events)
            self.events.clear()
            return ev

    def handle_rpc(self, method, params):
        """Bộ phân giải lệnh RPC (độc lập MQTT để dễ kiểm thử)."""
        if isinstance(params, str):
            try:
                params = json.loads(params)
            except ValueError:
                params = {}
        if not isinstance(params, dict):
            params = {}
        handlers = {
            "selectProgram": lambda: self.select_program(params.get("program")),
            "addDetergent":  self.add_detergent,
            "setDryTemp":    lambda: self.set_dry_temp(params.get("value"), params.get("delta", 0)),
            "start":         lambda: self.start(params.get("program")),
            "pause":         self.pause,
            "resume":        self.resume,
            "stop":          self.stop,
            "reset":         self.reset,
            "openDoor":      self.open_door,
            "closeDoor":     self.close_door,
            "clearFault":    self.clear_fault,
            "setIntensity":  lambda: self.set_intensity(params.get("level")),
            "setTimer":      lambda: self.set_timer(params.get("program"),
                                                    params.get("minutes"), params.get("at")),
            "cancelTimer":   self.cancel_timer,
            "simulateFault": lambda: self.simulate_fault(params.get("type")),
        }
        if method == "getState":
            self._log_cmd(method, params, True, "Đã gửi trạng thái")
            return self.telemetry()
        if method not in handlers:
            ok, msg = False, "Không hỗ trợ method: %s" % method
        else:
            ok, msg = handlers[method]()
        with self.lock:
            if ok:
                self.tick(0.001)   # cập nhật cảm biến/cơ cấu chấp hành ngay, không chờ chu kỳ sau
            self._log_cmd(method, params, ok, msg)
            return {"success": ok, "message": msg, "state": self.state}

    def _log_cmd(self, method, params, ok, msg):
        """Ghi lại mỗi lần bấm nút: in ra console, đưa vào bảng thông báo và telemetry last_cmd_*."""
        with self.lock:
            label = CMD_LABEL.get(method, str(method))
            detail = ", ".join("%s=%s" % kv for kv in params.items()) if params else ""
            vi = label + (" (%s)" % detail if detail else "")
            now = self.clock().strftime("%H:%M:%S")
            self.cmd_count += 1
            self.last_cmd = {"vi": vi, "result": "OK" if ok else msg, "ok": ok, "time": now}
            print("[NÚT %s] %-40s -> %s | trạng thái: %s"
                  % (now, vi, "✔ OK" if ok else "✘ " + msg, STATES[self.state][1]))
            self._event("🔘 %s → %s" % (vi, "✔ thành công" if ok else "✘ " + msg))


# =========================================================== MQTT client
class CoreIoTLink:
    def __init__(self, machine, token, host, port):
        self.m = machine
        self.host = host
        self.port = port
        self.connected = False
        self._sent = {}             # giá trị đã gửi gần nhất của từng trường
        self._next_full = 0.0       # thời điểm gửi bản đầy đủ tiếp theo
        self._pub_lock = threading.Lock()
        try:  # paho-mqtt >= 2.0
            self.c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="washer-dryer-sim")
        except AttributeError:  # paho-mqtt 1.x
            self.c = mqtt.Client(client_id="washer-dryer-sim")
        self.c.username_pw_set(token)
        self.c.on_connect = self._on_connect
        self.c.on_disconnect = self._on_disconnect
        self.c.on_message = self._on_message
        self.c.reconnect_delay_set(1, 30)

    def start(self):
        print("Kết nối tới %s:%d ..." % (self.host, self.port))
        self.c.connect_async(self.host, self.port, keepalive=30)
        self.c.loop_start()

    def stop(self):
        self.c.loop_stop()
        self.c.disconnect()

    def _on_connect(self, client, _userdata, _flags, rc, _properties=None):
        if getattr(rc, "value", rc) != 0:
            print("Kết nối thất bại (rc=%s). Kiểm tra lại ACCESS_TOKEN / host." % rc)
            return
        self.connected = True
        self._next_full = 0.0       # vừa (re)connect -> gửi lại đầy đủ
        print("Đã kết nối CoreIoT.")
        client.subscribe("v1/devices/me/rpc/request/+", qos=1)
        client.subscribe("v1/devices/me/attributes", qos=1)
        client.subscribe("v1/devices/me/attributes/response/+", qos=1)
        client.publish("v1/devices/me/attributes", json.dumps({
            "model": "WD-SIM-01",
            "firmware": "1.3.0",
            "programs": ",".join(PROGRAMS),
            "drum_capacity_l": DRUM_CAPACITY_L,
        }), qos=1)
        client.publish("v1/devices/me/attributes/request/1",
                       json.dumps({"sharedKeys": "washTemp,dryTemp,spinSpeed,timeScale"}), qos=1)

    def _on_disconnect(self, _client, _userdata, *_args):
        self.connected = False
        print("Mất kết nối, đang thử kết nối lại...")

    def _on_message(self, client, _userdata, msg):
        try:
            payload = json.loads(msg.payload.decode("utf-8") or "{}")
        except (ValueError, UnicodeDecodeError):
            payload = {}
        if not isinstance(payload, dict):
            payload = {}
        topic = msg.topic
        if topic.startswith("v1/devices/me/rpc/request/"):
            req_id = topic.rsplit("/", 1)[-1]
            result = self.m.handle_rpc(payload.get("method"), payload.get("params"))
            client.publish("v1/devices/me/rpc/response/" + req_id, json.dumps(result, ensure_ascii=False), qos=1)
            self.publish_telemetry()  # cập nhật dashboard ngay
        elif topic.startswith("v1/devices/me/attributes/response/"):
            self.m.apply_shared(payload.get("shared", {}))
        elif topic == "v1/devices/me/attributes":
            self.m.apply_shared(payload)

    def publish_telemetry(self):
        """Gửi telemetry: chỉ các trường đã đổi (giảm băng thông/lưu trữ), đủ mọi trường mỗi FULL_SNAPSHOT_S."""
        data = self.m.telemetry()
        if not self.connected:
            return data
        with self._pub_lock:        # gọi từ cả vòng lặp chính lẫn luồng MQTT (khi bấm nút)
            now = time.monotonic()
            if now >= self._next_full:
                changed = data
                self._next_full = now + FULL_SNAPSHOT_S
            else:
                changed = {k: v for k, v in data.items() if self._sent.get(k) != v}
            self._sent = data
            # Mỗi sự kiện có timestamp riêng để không bị ghi đè khi nhiều sự kiện trong 1 chu kỳ
            ts = int(time.time() * 1000)
            events = self.m.pop_events()
            records = [{"ts": ts - len(events) + i, "values": {"last_event": e}} for i, e in enumerate(events)]
            if changed:
                records.append({"ts": ts, "values": changed})
            if records:
                self.c.publish("v1/devices/me/telemetry", json.dumps(records, ensure_ascii=False), qos=1)
        return data


def main():
    ap = argparse.ArgumentParser(description="Mô phỏng máy giặt sấy cho CoreIoT")
    ap.add_argument("--token", default=os.environ.get("COREIOT_TOKEN", ACCESS_TOKEN))
    ap.add_argument("--host", default=os.environ.get("COREIOT_HOST", COREIOT_HOST))
    ap.add_argument("--port", type=int, default=int(os.environ.get("COREIOT_PORT", COREIOT_PORT)))
    ap.add_argument("--auto", nargs="?", const=DEFAULT_PROGRAM, metavar="PROGRAM",
                    help="tự đổ xà phòng và chạy 1 chế độ khi khởi động (mặc định %s)" % DEFAULT_PROGRAM)
    ap.add_argument("--offline", action="store_true", help="chạy không kết nối, chỉ in telemetry")
    ap.add_argument("--scale", type=float, default=None, help="hệ số thời gian (ghi đè TIME_SCALE)")
    args = ap.parse_args()

    machine = WasherDryer()
    if args.scale is not None:
        machine.time_scale = max(TIME_SCALE_MIN, min(TIME_SCALE_MAX, args.scale))

    link = None
    if not args.offline:
        if mqtt is None:
            sys.exit("Thiếu thư viện: chạy  pip install paho-mqtt")
        if (not args.token or "PASTE" in args.token) and sys.stdin.isatty():
            # Không có Yolo UNO vẫn demo được: chỉ cần token của device trên CoreIoT
            args.token = input("Dán Access Token của device trên CoreIoT (Enter để chạy offline): ").strip()
            if not args.token:
                args.offline = True
        if not args.offline and (not args.token or "PASTE" in args.token):
            sys.exit("Chưa có Access Token: dán token vào ACCESS_TOKEN trong file, hoặc chạy với --token <TOKEN>")
    if not args.offline:
        link = CoreIoTLink(machine, args.token, args.host, args.port)
        link.start()

    if args.auto:
        machine.add_detergent()
        print("Auto start:", *machine.start(args.auto))

    stop_flag = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM):
        signal.signal(sig, lambda *_: stop_flag.set())

    last = time.monotonic()
    next_pub = 0.0
    while not stop_flag.is_set():
        now = time.monotonic()
        # Nếu máy tính bị treo/ngủ, không tua cả mẻ trong một lần (giữ khóa lâu, bỏ qua cảnh báo)
        machine.tick(min(now - last, MAX_REAL_DT_S) * machine.time_scale)
        last = now
        if now >= next_pub:
            if link:
                data = link.publish_telemetry()
            else:
                data = machine.telemetry()
                machine.pop_events()
            print("%s %-9s LED=%-12s %-12s water=%5.1f%% Tw=%5.1fC Td=%5.1fC moist=%5.1f%% rpm=%4d "
                  "P=%4dW %5.1f%% còn %5.1f phút %s" % (
                      data["rtc_time"], data["state"], data["led_mode"], data["program"], data["water_level"],
                      data["water_temp"], data["drum_temp"], data["cloth_moisture"], data["motor_rpm"],
                      data["power_w"], data["progress"], data["remaining_min"],
                      "" if data["alarm_level"] == 0 else "!! " + data["alarm"]))
            next_pub = now + TELEMETRY_INTERVAL_S
        stop_flag.wait(0.2)

    if link:
        link.stop()
    print("Đã dừng mô phỏng.")


if __name__ == "__main__":
    main()
