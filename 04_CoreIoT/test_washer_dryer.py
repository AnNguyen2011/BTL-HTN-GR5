# -*- coding: utf-8 -*-
"""
Bộ kiểm thử an toàn cho máy giặt sấy mô phỏng.
Chạy:  python -m unittest -v test_washer_dryer.py
"""
import datetime
import json
import threading
import io
import contextlib
import unittest

import washer_dryer_sim as sim


class FakeClock:
    """Đồng hồ giả để kiểm thử hẹn giờ theo giờ thực."""
    def __init__(self, t):
        self.t = t

    def __call__(self):
        return self.t


def make(clock=None):
    """Máy mới, đã đổ xà phòng sẵn (đa số test không xét xà phòng)."""
    m = sim.WasherDryer(clock=clock)
    m.detergent = True
    return m


def run(m, seconds, step=5):
    for _ in range(int(seconds / step)):
        m.tick(step)


def run_until(m, states, limit=20000, step=5):
    t = 0
    while m.state not in states and t < limit:
        m.tick(step)
        t += step
    return t


class Base(unittest.TestCase):
    def setUp(self):
        sim.random.seed(1)
        self._quiet = contextlib.redirect_stdout(io.StringIO())
        self._quiet.__enter__()
        self.m = make()

    def tearDown(self):
        self._quiet.__exit__(None, None, None)


class TestPrograms(Base):
    def test_all_programs_complete(self):
        for prog in sim.PROGRAMS:
            m = make()
            self.assertEqual(m.start(prog), (True, "OK"))
            run_until(m, ("DONE", "FAULT"))
            self.assertEqual(m.state, "DONE", prog)
            self.assertEqual(m.water_level, 0.0, prog)
            run(m, 60)   # chờ lồng dừng hẳn rồi mới mở khóa cửa
            self.assertEqual(m.motor_rpm, 0, prog)
            self.assertFalse(m.door_locked, prog)
            self.assertEqual(m.telemetry()["progress"], 100.0)

    def test_dry_program_reaches_target_moisture(self):
        self.m.start("normal45")
        run_until(self.m, ("DONE",))
        self.assertLessEqual(self.m.cloth_moisture, 3.0)
        self.assertLessEqual(self.m.drum_temp, 50.0)

    def test_phase_order(self):
        self.m.start("normal45")
        seen = []
        while self.m.state != "DONE":
            if not seen or seen[-1] != self.m.state:
                seen.append(self.m.state)
            self.m.tick(5)
        order = [s for i, s in enumerate(seen) if s not in seen[:i]]
        self.assertEqual(order, ["FILLING", "WASHING", "DRAINING", "RINSING", "SPINNING", "DRYING", "COOLING"])

    def test_invalid_program_rejected(self):
        self.assertFalse(self.m.start("abc")[0])
        self.assertEqual(self.m.state, "IDLE")

    def test_cannot_start_twice(self):
        self.m.start("quick15")
        self.assertFalse(self.m.start("normal45")[0])


class TestTimedPrograms(Base):
    def test_each_program_runs_exactly_its_planned_minutes(self):
        for prog in sim.PROGRAMS:
            m = make()
            m.start(prog)
            self.assertAlmostEqual(m.remaining_s(), sim.plan_minutes(prog) * 60, delta=1)
            t = run_until(m, ("DONE", "FAULT"), step=1)
            self.assertEqual(m.state, "DONE", prog)
            self.assertEqual(t, sim.plan_minutes(prog) * 60, prog)

    def test_named_durations(self):
        self.assertEqual(sim.plan_minutes("quick15"), 15)
        self.assertEqual(sim.plan_minutes("normal45"), 45)
        self.assertEqual(sim.plan_minutes("full90"), 90)
        self.assertEqual(sim.plan_minutes("blanket120"), 120)

    def test_remaining_time_counts_down_correctly(self):
        self.m.start("normal45")
        run(self.m, 600, step=1)
        self.assertAlmostEqual(self.m.telemetry()["remaining_min"], 35.0, delta=0.1)

    def test_select_shows_plan_before_start(self):
        self.assertTrue(self.m.select_program("quick15")[0])
        t = self.m.telemetry()
        self.assertEqual(t["plan_total_min"], 15)
        self.assertEqual(t["plan_program"], "Giặt sấy nhanh 15'")
        self.assertEqual(t["plan_html"].count("class='c todo'"), 6)
        self.assertIn("Sấy 6'", t["plan_html"])

    def test_dry_temp_shown_when_selecting(self):
        expect = {"quick15": "75 °C", "normal45": "70 °C", "full90": "65 °C",
                  "blanket120": "60 °C", "wash30": "Không sấy", "dry40": "70 °C"}
        for prog, txt in expect.items():
            self.m.select_program(prog)
            self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], txt, prog)
        self.m.select_program("dry40")
        self.assertEqual(self.m.telemetry()["plan_wash_temp_vi"], "Không giặt")

    def test_dry_temp_follows_intensity_and_attribute(self):
        self.m.select_program("normal45")
        self.m.set_intensity(1)
        self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], "60 °C")
        self.m.set_intensity(3)
        self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], "75 °C")
        self.m.apply_shared({"dryTemp": 999})
        self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], "80 °C")   # kẹp an toàn

    def test_drum_holds_shown_dry_temp(self):
        for prog in ("quick15", "normal45", "full90", "blanket120", "dry40"):
            m = make()
            m.start(prog)
            shown = m.telemetry()["plan_dry_temp"]
            run_until(m, ("DRYING",))
            dur = m.steps[m.step_idx][1]["dur"]
            run(m, dur * 0.8, step=1)
            self.assertAlmostEqual(m.drum_temp, shown, delta=4, msg=prog)

    def test_plan_highlights_current_step(self):
        self.m.start("quick15")
        run_until(self.m, ("WASHING",))
        html = self.m.telemetry()["plan_html"]
        self.assertEqual(html.count("'c done'"), 1)
        self.assertIn("<span class='c cur'>Giặt 4'</span>", html)

    def test_start_uses_selected_program(self):
        self.m.select_program("full90")
        self.m.start()
        self.assertEqual(self.m.program_key, "full90")

    def test_cannot_select_while_running(self):
        self.m.start("quick15")
        self.assertFalse(self.m.select_program("full90")[0])
        self.assertFalse(self.m.select_program("xyz")[0])


class TestDryTempAdjust(Base):
    def test_set_value_and_delta(self):
        self.m.select_program("normal45")                      # mặc định 70
        self.assertTrue(self.m.set_dry_temp(60)[0])
        self.assertTrue(self.m.set_dry_temp(delta=-5)[0])
        t = self.m.telemetry()
        self.assertEqual(t["plan_dry_temp_vi"], "55 °C")
        self.assertEqual(t["plan_dry_temp_src"], "Người dùng chỉnh")

    def test_limits_and_bad_input_keep_old_value(self):
        self.m.select_program("normal45")
        self.m.set_dry_temp(80)
        self.assertFalse(self.m.set_dry_temp(delta=5)[0])
        self.assertFalse(self.m.set_dry_temp(30)[0])
        self.assertFalse(self.m.set_dry_temp(95)[0])
        self.assertFalse(self.m.set_dry_temp("abc")[0])
        self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], "80 °C")

    def test_rejected_for_program_without_drying(self):
        self.m.select_program("wash30")
        self.assertFalse(self.m.set_dry_temp(60)[0])

    def test_selecting_new_program_restores_default(self):
        self.m.select_program("normal45")
        self.m.set_dry_temp(50)
        self.m.select_program("quick15")
        t = self.m.telemetry()
        self.assertEqual((t["plan_dry_temp_vi"], t["plan_dry_temp_src"]), ("75 °C", "Mặc định chế độ"))

    def test_change_while_drying_drum_follows(self):
        self.m.select_program("dry40")
        self.m.set_dry_temp(55)
        self.m.start()
        run(self.m, 900, step=1)
        self.assertAlmostEqual(self.m.drum_temp, 55, delta=4)
        self.assertTrue(self.m.handle_rpc("setDryTemp", {"value": 75})["success"])
        run(self.m, 600, step=1)
        self.assertAlmostEqual(self.m.drum_temp, 75, delta=4)
        self.assertNotEqual(self.m.state, "FAULT")

    def test_rpc_delta(self):
        self.m.select_program("dry40")
        self.assertTrue(self.m.handle_rpc("setDryTemp", {"delta": 5})["success"])
        self.assertEqual(self.m.telemetry()["plan_dry_temp_vi"], "75 °C")


class TestDetergent(Base):
    def setUp(self):
        super().setUp()
        self.m = sim.WasherDryer()       # máy thật: chưa có xà phòng

    def test_warning_when_no_detergent(self):
        t = self.m.telemetry()
        self.assertFalse(t["detergent_ok"])
        self.assertIn("Chưa đổ xà phòng", t["alarm"])
        self.assertEqual(t["alarm_level"], 1)
        self.assertEqual(t["led_mode"], "green_steady")   # chỉ là cảnh báo, không phải lỗi

    def test_wash_program_blocked_without_detergent(self):
        ok, msg = self.m.start("normal45")
        self.assertFalse(ok)
        self.assertIn("xà phòng", msg)
        self.assertEqual(self.m.state, "IDLE")
        self.assertFalse(self.m.set_timer("normal45", minutes=10)[0])

    def test_dry_only_does_not_need_detergent(self):
        self.m.select_program("dry40")
        self.assertNotIn("xà phòng", self.m.telemetry()["alarm"])
        self.assertTrue(self.m.start("dry40")[0])

    def test_detergent_consumed_after_start(self):
        self.m.add_detergent()
        self.assertNotIn("xà phòng", self.m.telemetry()["alarm"])
        self.m.start("quick15")
        self.assertFalse(self.m.detergent)
        t = self.m.telemetry()
        self.assertTrue(t["detergent_ok"])
        self.assertNotIn("xà phòng", t["alarm"])
        run_until(self.m, ("DONE",))
        self.assertIn("Chưa đổ xà phòng", self.m.telemetry()["alarm"])
        self.assertFalse(self.m.start("quick15")[0])

    def test_cannot_add_detergent_while_running(self):
        self.m.start("dry40")
        self.assertFalse(self.m.add_detergent()[0])

    def test_timer_fires_only_with_detergent(self):
        self.m.add_detergent()
        self.m.set_timer("quick15", minutes=5)
        self.m.detergent = False             # ai đó lấy xà phòng ra khi đang chờ
        run(self.m, 400)
        self.assertEqual(self.m.state, "IDLE")


class TestLed(Base):
    def test_led_modes(self):
        self.assertEqual(self.m.led_mode(), "green_steady")           # sẵn sàng
        self.m.start("quick15")
        run(self.m, 10)
        self.assertEqual(self.m.led_mode(), "green_blink")            # đang chạy
        self.m.pause()
        self.assertEqual(self.m.led_mode(), "green_steady")           # tạm dừng
        self.m.resume()
        self.m.simulate_fault("door")
        run(self.m, 5)
        self.assertEqual(self.m.led_mode(), "red_blink")              # lỗi
        self.assertFalse(self.m.reset()[0])                           # cửa còn mở -> từ chối
        self.m.close_door()
        self.assertTrue(self.m.reset()[0])
        run_until(self.m, ("IDLE",))
        self.assertEqual(self.m.led_mode(), "green_steady")           # sau reset

    def test_led_during_recovery_is_blinking(self):
        self.m.start("quick15")
        run(self.m, 200)
        self.m.stop()
        self.assertEqual(self.m.state, "DRAINING")
        self.assertEqual(self.m.led_mode(), "green_blink")


class TestDoorSafety(Base):
    def test_cannot_start_with_door_open(self):
        self.m.open_door()
        self.assertFalse(self.m.start("quick15")[0])

    def test_door_locked_while_running_and_paused(self):
        self.m.start("quick15")
        run(self.m, 60)
        self.assertFalse(self.m.open_door()[0])
        self.m.pause()
        run(self.m, 5)
        self.assertFalse(self.m.open_door()[0])

    def test_door_locked_while_hot(self):
        self.m.start("dry40")
        run_until(self.m, ("COOLING",))
        self.m.drum_temp = 70
        self.m.pause()
        run(self.m, 5)
        self.assertTrue(self.m.door_locked)

    def test_door_locked_while_water_in_drum_after_fault(self):
        self.m.start("quick15")
        self.m.simulate_fault("drain_blocked")
        run_until(self.m, ("FAULT",))
        self.assertEqual(self.m.fault_code, "DRAIN_BLOCKED")
        self.assertGreater(self.m.water_level, 0)
        self.assertFalse(self.m.open_door()[0])

    def test_door_opened_while_running_triggers_fault_and_stops(self):
        self.m.start("normal45")
        run(self.m, 300)
        self.m.simulate_fault("door")
        run(self.m, 60)
        self.assertEqual(self.m.state, "FAULT")
        self.assertEqual(self.m.fault_code, "DOOR_OPEN")
        self.assertFalse(self.m.heater)
        self.assertEqual(self.m.motor_rpm, 0)

    def test_clear_fault_requires_closed_door(self):
        self.m.start("quick15")
        run(self.m, 60)
        self.m.simulate_fault("door")
        run(self.m, 5)
        self.assertFalse(self.m.clear_fault()[0])
        self.m.close_door()
        self.assertTrue(self.m.clear_fault()[0])

    def test_door_stays_locked_until_drum_stops(self):
        self.m.start("wash30")   # kết thúc ngay sau bước vắt tốc độ cao
        run_until(self.m, ("DONE",), step=1)
        self.m.tick(1)
        self.assertGreater(self.m.motor_rpm, 0)
        self.assertFalse(self.m.open_door()[0])

    def test_resume_requires_closed_door(self):
        self.m.start("quick15")
        run(self.m, 10)
        self.m.pause()
        self.m.door_open = True
        self.assertFalse(self.m.resume()[0])


class TestThermalSafety(Base):
    def test_overheat_cuts_heater(self):
        self.m.start("dry40")
        self.m.simulate_fault("overheat")
        run_until(self.m, ("FAULT",))
        self.assertEqual(self.m.fault_code, "OVERHEAT")
        run(self.m, 5)
        self.assertFalse(self.m.heater)
        self.assertEqual(self.m.power_w, 0)

    def test_drum_never_exceeds_limit_without_fault(self):
        for level in (1, 2, 3):
            m = make()
            m.apply_shared({"dryTemp": 999})
            m.set_intensity(level)
            m.start("dry40")
            peak = 0
            while m.state != "DONE":
                m.tick(5)
                peak = max(peak, m.drum_temp)
                self.assertNotEqual(m.state, "FAULT")
            self.assertLess(peak, sim.OVERHEAT_LIMIT_C)

    def test_no_dry_heating_without_water(self):
        self.m.start("normal45")
        self.m.simulate_fault("no_water")
        while self.m.state == "FILLING":
            self.m.tick(5)
            self.assertFalse(self.m.heater)
        self.assertEqual(self.m.fault_code, "FILL_TIMEOUT")

    def test_wash_temp_attribute_clamped(self):
        self.m.apply_shared({"washTemp": 500, "spinSpeed": 99999, "timeScale": -3})
        self.assertEqual(self.m.cfg_wash_temp, 90.0)
        self.assertEqual(self.m.cfg_spin, 1400.0)
        self.assertEqual(self.m.time_scale, 1.0)

    def test_bad_attribute_type_ignored(self):
        self.m.apply_shared({"dryTemp": "abc", "washTemp": None})
        self.assertIsNone(self.m.cfg_dry_temp)
        self.assertIsNone(self.m.cfg_wash_temp)


class TestFaultsAndRecovery(Base):
    def test_fill_timeout(self):
        self.m.simulate_fault("no_water")
        self.m.start("quick15")
        run_until(self.m, ("FAULT",))
        self.assertEqual(self.m.fault_code, "FILL_TIMEOUT")
        self.assertFalse(self.m.inlet_valve)

    def test_clear_fault_drains_then_idle(self):
        self.m.start("quick15")
        self.m.simulate_fault("drain_blocked")
        run_until(self.m, ("FAULT",))
        self.assertTrue(self.m.clear_fault()[0])
        self.assertEqual(self.m.state, "DRAINING")
        run_until(self.m, ("IDLE",))
        self.assertEqual(self.m.water_level, 0)
        self.assertTrue(self.m.open_door()[0])

    def test_stop_rejected_in_fault(self):
        self.m.simulate_fault("no_water")
        self.m.start("quick15")
        run_until(self.m, ("FAULT",))
        self.assertFalse(self.m.stop()[0])

    def test_unbalance_limits_spin(self):
        self.m.start("quick15")
        self.m.simulate_fault("unbalance")
        run_until(self.m, ("SPINNING",))
        run(self.m, 200)
        self.assertTrue(self.m.spin_limited)
        self.assertLessEqual(self.m.motor_rpm, 600)

    def test_cannot_pause_during_recovery(self):
        self.m.start("quick15")
        run(self.m, 200)
        self.m.stop()
        self.assertFalse(self.m.pause()[0])

    def test_invalid_fault_type(self):
        self.assertFalse(self.m.simulate_fault("explode")[0])


class TestReset(Base):
    def test_reset_from_every_state_ends_idle_and_safe(self):
        for target in ("FILLING", "WASHING", "SPINNING", "DRYING", "PAUSED", "FAULT", "WAITING", "DONE"):
            m = make()
            if target == "WAITING":
                m.set_timer("quick15", minutes=30)
            elif target == "FAULT":
                m.start("dry40")
                m.simulate_fault("overheat")
                run_until(m, ("FAULT",))
            elif target == "PAUSED":
                m.start("quick15")
                run(m, 300)
                m.pause()
            elif target == "DONE":
                m.start("quick15")
                run_until(m, ("DONE",))
            else:
                m.start("normal45")
                run_until(m, (target,))
                run(m, 30)
            self.assertTrue(m.reset()[0], target)
            run_until(m, ("IDLE",))
            self.assertEqual(m.state, "IDLE", target)
            self.assertEqual(m.water_level, 0, target)
            self.assertLessEqual(m.drum_temp, sim.DOOR_SAFE_TEMP_C, target)
            self.assertFalse(m.injected, target)
            self.assertEqual(m.led_mode(), "green_steady", target)


class TestTimer(Base):
    def test_timer_minutes_starts_program(self):
        self.assertTrue(self.m.set_timer("quick15", minutes=10)[0])
        self.assertEqual(self.m.state, "WAITING")
        self.assertEqual(self.m.led_mode(), "green_steady")
        run(self.m, 595)
        self.assertEqual(self.m.state, "WAITING")
        run(self.m, 10)
        self.assertEqual(self.m.state, "FILLING")
        self.assertEqual(self.m.program_key, "quick15")

    def test_timer_at_real_clock(self):
        clock = FakeClock(datetime.datetime(2026, 10, 20, 21, 0, 0))
        m = make(clock)
        self.assertTrue(m.set_timer("normal45", at="21:30")[0])
        self.assertEqual(m.telemetry()["timer_text"], "Chạy lúc 21:30")
        m.tick(5)
        self.assertEqual(m.state, "WAITING")
        clock.t = datetime.datetime(2026, 10, 20, 21, 30, 0)
        m.tick(1)
        self.assertEqual(m.state, "FILLING")

    def test_timer_at_past_time_rolls_to_next_day(self):
        clock = FakeClock(datetime.datetime(2026, 10, 20, 22, 0, 0))
        m = make(clock)
        m.set_timer("quick15", at="06:00")
        self.assertEqual(m.timer_at, datetime.datetime(2026, 10, 21, 6, 0, 0))

    def test_timer_validation(self):
        self.assertFalse(self.m.set_timer("quick15", minutes=0)[0])
        self.assertFalse(self.m.set_timer("quick15", minutes=99999)[0])
        self.assertFalse(self.m.set_timer("quick15", minutes="x")[0])
        self.assertFalse(self.m.set_timer("quick15", at="25:99")[0])
        self.assertFalse(self.m.set_timer("nope", minutes=5)[0])
        self.m.start("quick15")
        self.assertFalse(self.m.set_timer("quick15", minutes=5)[0])

    def test_timer_blocked_when_door_opened_while_waiting(self):
        self.m.set_timer("quick15", minutes=5)
        self.m.door_open = True
        run(self.m, 400)
        self.assertEqual(self.m.state, "IDLE")

    def test_cancel_timer(self):
        self.m.set_timer("quick15", minutes=5)
        self.assertTrue(self.m.cancel_timer()[0])
        self.assertEqual(self.m.state, "IDLE")
        run(self.m, 600)
        self.assertEqual(self.m.state, "IDLE")


class TestIntensity(Base):
    def test_levels_change_tumble_speed(self):
        speeds = {}
        for level in (1, 2, 3):
            m = make()
            m.set_intensity(level)
            m.start("normal45")
            run_until(m, ("WASHING",))
            run(m, 10, step=1)
            speeds[level] = m.motor_rpm
        self.assertLess(speeds[1], speeds[2])
        self.assertLess(speeds[2], speeds[3])

    def test_invalid_or_running_change_rejected(self):
        self.assertFalse(self.m.set_intensity(5)[0])
        self.assertFalse(self.m.set_intensity("abc")[0])
        self.m.start("quick15")
        self.assertFalse(self.m.set_intensity(3)[0])


class TestButtonFeedback(Base):
    def test_every_press_logged_to_console_and_event_table(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.m.pop_events()
            self.m.handle_rpc("selectProgram", {"program": "quick15"})
            self.m.handle_rpc("start", {})
        console = out.getvalue()
        self.assertIn("[NÚT", console)
        self.assertIn("Chọn chế độ (program=quick15)", console)
        self.assertIn("✔ OK", console)
        events = self.m.pop_events()
        self.assertTrue(any("🔘 Bắt đầu" in e and "thành công" in e for e in events))

    def test_rejected_press_reports_reason(self):
        self.m.handle_rpc("start", {})
        self.m.handle_rpc("openDoor", {})
        t = self.m.telemetry()
        self.assertFalse(t["last_cmd_ok"])
        self.assertEqual(t["last_cmd_vi"], "Mở cửa")
        self.assertIn("Cửa đang khóa", t["last_cmd_result"])
        self.assertEqual(t["cmd_count"], 2)
        self.assertTrue(any("✘ Cửa đang khóa" in e for e in self.m.pop_events()))

    def test_sensors_update_immediately_after_press(self):
        self.m.handle_rpc("start", {"program": "quick15"})
        t = self.m.telemetry()            # chưa chạy tick nào của vòng lặp chính
        self.assertTrue(t["inlet_valve"])
        self.assertTrue(t["door_locked"])
        self.assertEqual(t["led_mode"], "green_blink")
        self.m.handle_rpc("pause", {})
        self.assertFalse(self.m.telemetry()["inlet_valve"])


class FakeMqtt:
    def __init__(self):
        self.sent = []

    def publish(self, topic, payload, qos=0):
        self.sent.append((topic, json.loads(payload)))


def make_link(machine):
    link = sim.CoreIoTLink.__new__(sim.CoreIoTLink)   # bỏ qua kết nối mạng thật
    link.m, link.c, link.connected = machine, FakeMqtt(), True
    link._sent, link._next_full, link._pub_lock = {}, 0.0, threading.Lock()
    return link


class TestRegressions(Base):
    def test_select_after_done_shows_new_program(self):
        self.m.start("quick15")
        run_until(self.m, ("DONE",))
        self.m.select_program("full90")
        t = self.m.telemetry()
        self.assertEqual((t["plan_program"], t["plan_total_min"], t["state"]), ("Giặt sấy kỹ 90'", 90, "IDLE"))
        self.assertNotIn("done", t["plan_html"])

    def test_plan_all_done_after_finish(self):
        self.m.start("quick15")
        run_until(self.m, ("DONE",))
        self.assertEqual(self.m.telemetry()["plan_html"].count("'c done'"), 6)

    def test_event_queue_bounded_when_offline(self):
        for i in range(1000):
            self.m._event("e%d" % i)
        ev = self.m.pop_events()
        self.assertEqual(len(ev), sim.MAX_PENDING_EVENTS)
        self.assertEqual(ev[-1], "e999")            # giữ các sự kiện mới nhất

    def test_no_vibration_when_drum_still(self):
        run(self.m, 60)
        self.assertEqual(self.m.vibration, 0.0)

    def test_recovery_drain_ends_as_soon_as_empty(self):
        self.m.start("normal45")
        run_until(self.m, ("WASHING",))
        self.m.stop()
        t = run_until(self.m, ("IDLE",), step=1)
        self.assertLess(t, sim.RECOVERY_S["DRAINING"])
        self.assertEqual(self.m.water_level, 0)

    def test_paused_remaining_time_frozen_and_door_locked(self):
        self.m.start("normal45")
        run(self.m, 300)
        self.m.pause()
        r = self.m.remaining_s()
        run(self.m, 300)
        self.assertEqual(self.m.remaining_s(), r)
        self.assertTrue(self.m.door_locked)


class TestPublishing(Base):
    def test_first_publish_is_full_then_only_changes(self):
        link = make_link(self.m)
        link.publish_telemetry()
        full = link.c.sent[-1][1][-1]["values"]
        self.assertEqual(set(full), set(self.m.telemetry()))
        n = len(link.c.sent)
        link.publish_telemetry()                      # không có gì đổi -> không gửi, hoặc chỉ gửi đồng hồ
        if len(link.c.sent) > n:
            self.assertLessEqual(set(link.c.sent[-1][1][-1]["values"]), {"rtc_time", "rtc_date"})

    def test_changes_and_events_are_sent(self):
        link = make_link(self.m)
        link.publish_telemetry()
        self.m.handle_rpc("start", {"program": "quick15"})
        link.publish_telemetry()
        recs = link.c.sent[-1][1]
        values = recs[-1]["values"]
        self.assertEqual(values["state"], "FILLING")
        self.assertTrue(values["inlet_valve"])
        self.assertNotIn("intensity", values)          # không đổi -> không gửi lại
        self.assertNotIn("water_used_l", values)
        self.assertTrue(any("last_event" in r["values"] for r in recs[:-1]))
        ts = [r["ts"] for r in recs]
        self.assertEqual(len(ts), len(set(ts)))          # mỗi bản ghi một timestamp

    def test_full_snapshot_after_interval(self):
        link = make_link(self.m)
        link.publish_telemetry()
        link._next_full = 0.0
        link.publish_telemetry()
        self.assertEqual(set(link.c.sent[-1][1][-1]["values"]), set(self.m.telemetry()))

    def test_nothing_sent_when_offline(self):
        link = make_link(self.m)
        link.connected = False
        link.publish_telemetry()
        self.assertEqual(link.c.sent, [])


class TestRpc(Base):
    def test_rpc_dispatch_and_bad_input(self):
        self.assertTrue(self.m.handle_rpc("start", {"program": "quick15"})["success"])
        self.assertFalse(self.m.handle_rpc("start", {"program": "quick15"})["success"])
        self.assertFalse(self.m.handle_rpc("nope", None)["success"])
        self.assertTrue(self.m.handle_rpc("pause", "not json")["success"])
        self.assertIn("state", self.m.handle_rpc("getState", None))
        self.assertFalse(self.m.handle_rpc("setTimer", ["x"])["success"])

    def test_telemetry_keys(self):
        t = self.m.telemetry()
        for k in ("led_mode", "phase_code", "rtc_time", "rtc_date", "timer_text", "intensity", "motor_load"):
            self.assertIn(k, t)

    def test_phase_code_kept_when_paused(self):
        self.m.start("quick15")
        run_until(self.m, ("WASHING",))
        self.m.pause()
        t = self.m.telemetry()
        self.assertEqual(t["state_code"], 9)
        self.assertEqual(t["phase_code"], 2)

    def test_phase_code_kept_on_fault(self):
        self.m.start("dry40")
        self.m.simulate_fault("overheat")
        run_until(self.m, ("FAULT",))
        t = self.m.telemetry()
        self.assertEqual((t["state_code"], t["phase_code"], t["led_mode"]), (10, 6, "red_blink"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
