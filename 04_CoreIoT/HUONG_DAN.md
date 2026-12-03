# Máy giặt sấy thông minh trên CoreIoT — Hướng dẫn nhanh

## 1. Tạo thiết bị trên CoreIoT
1. Đăng nhập https://app.coreiot.io → **Entities → Devices → +  Add new device**.
2. Đặt tên thiết bị **bắt đầu bằng `WasherDryer`** (ví dụ `WasherDryer`, `WasherDryer-01`).
   Dashboard tự tìm thiết bị theo tên này.
3. Mở thiết bị → **Copy access token**.

## 2. Chạy mô phỏng
```bash
pip install paho-mqtt
```
Mở `washer_dryer_sim.py`, dán token vào dòng:
```python
ACCESS_TOKEN = "PASTE_YOUR_ACCESS_TOKEN_HERE"
```
Rồi chạy:
```bash
python washer_dryer_sim.py          # chờ lệnh từ dashboard
python washer_dryer_sim.py --auto   # tự đổ xà phòng và chạy "Giặt sấy thường 45'" để demo
```
Khi thấy dòng `Đã kết nối CoreIoT.` là thành công. Nếu không kết nối được, mở thiết bị trên CoreIoT
→ **Check connectivity** để xem đúng host MQTT, rồi sửa `COREIOT_HOST`.

Tùy chọn khác: `--token <TOKEN>` (khỏi sửa file), `--scale 50` (tua nhanh hơn), `--offline` (chạy không cần mạng).

## 3. Import dashboard
**Dashboards → + → Import dashboard** → chọn `washer_dryer_dashboard.json`.
(Nên tạo thiết bị ở bước 1 trước; nếu CoreIoT hỏi alias, chọn thiết bị máy giặt sấy của bạn.)

Cách dùng trên dashboard: **bấm nút chế độ** (thẻ "Chế độ" hiện ngay tổng thời gian và từng bước)
→ **🧴 Đã đổ xà phòng** → **▶ BẮT ĐẦU**. Khi chạy, bước đang làm sáng xanh, bước xong có dấu ✓.

Dashboard gồm:
- **Đèn LED trạng thái**: xanh sáng đứng = sẵn sàng / tạm dừng / đã reset / chờ hẹn giờ;
  xanh nhấp nháy = đang chạy; đỏ nhấp nháy nhanh = lỗi.
- **Đồng hồ thời gian thực** (giờ của máy chạy mô phỏng) kèm trạng thái hẹn giờ.
- **Cường độ** Nhẹ/Vừa/Mạnh (3 vạch) và thanh tải động cơ theo thời gian thực.
- **Thanh giai đoạn**: Cấp nước → Giặt → Xả → Giũ → Vắt khô → Sấy → Làm nguội → Hoàn tất
  (xanh dương = đang ở bước này, cam = tạm dừng, đỏ = lỗi).
- **Thẻ chế độ**: tên chế độ, tổng số phút, danh sách bước kèm số phút, trạng thái xà phòng
  (cam nhấp nháy "CHƯA ĐỔ XÀ PHÒNG" khi thiếu).
- Thẻ chương trình/tiến độ/còn lại/cảnh báo, 4 đồng hồ đo, 6 chỉ số phụ, 4 biểu đồ, nhật ký sự kiện.
- 30 nút: 6 chế độ, Đã đổ xà phòng/BẮT ĐẦU/Tạm dừng/Tiếp tục/Dừng/**RESET**, Mở/Đóng cửa,
  Xóa lỗi, 4 nút hẹn giờ + Hủy hẹn giờ, 3 mức cường độ, Lấy trạng thái, 6 nút giả lập lỗi.

## 4. Máy trạng thái
```
IDLE → FILLING → WASHING → DRAINING → (FILLING → RINSING → DRAINING) × n → SPINNING → DRYING → COOLING → DONE
                  bất kỳ trạng thái chạy nào ── pause ──► PAUSED ── resume ──► quay lại
                  lỗi (quá nhiệt / không cấp nước / nghẽn xả / mở cửa) ──► FAULT ── clearFault ──► xả nước, làm nguội ──► IDLE
```

| Chế độ (mã RPC) | Tổng | Các bước (phút) | Vắt | Cần xà phòng |
|---|---|---|---|---|
| Giặt sấy nhanh 15' (`quick15`) | 15' | Cấp nước 1 · Giặt 4 · Xả 1 · Vắt 2 · Sấy 6 · Nguội 1 | 800 rpm | Có |
| Giặt sấy thường 45' (`normal45`) | 45' | Cấp 2 · Giặt 12 · Xả 1 · Cấp 2 · Giũ 4 · Xả 1 · Vắt 4 · Sấy 16 · Nguội 3 | 1000 rpm | Có |
| Giặt sấy kỹ 90' (`full90`) | 90' | Giặt 25, giũ 2 lần, Vắt 6 · Sấy 33 · Nguội 4 | 1200 rpm | Có |
| Chăn mền 120' (`blanket120`) | 120' | Giặt 35, giũ 2 lần, Vắt 8 · Sấy 45 · Nguội 5 | 800 rpm | Có |
| Chỉ giặt 30' (`wash30`) | 30' | Giặt 12, giũ 1 lần, Vắt 7 | 1000 rpm | Có |
| Chỉ sấy 40' (`dry40`) | 40' | Sấy 36 · Nguội 4 | – | Không |

Mỗi bước kết thúc đúng số phút đã định, nên thời gian hiển thị luôn khớp với thực tế. Cường độ chỉ đổi
tốc độ đảo/vắt và nhiệt độ sấy, không đổi thời lượng. Thời gian được tua ×20: chế độ 45' chạy khoảng 2,3 phút thực.

**Phản hồi khi bấm nút**: mỗi lần bấm, kết quả hiện đồng thời ở 3 nơi:
1. **Console của code**: dòng `[NÚT 11:04:05] Bắt đầu -> ✔ OK | trạng thái: Cấp nước` (hoặc `✘` kèm lý do).
2. **Dashboard**: thẻ "Thông báo lệnh" (xanh = thành công, đỏ = bị từ chối kèm lý do) và một dòng trong
   bảng "Nhật ký sự kiện"; nút bị từ chối còn hiện thông báo lỗi ngay trên nút.
3. **Cảm biến trên CoreIoT**: telemetry được gửi ngay sau lệnh (không chờ chu kỳ 2 giây), thẻ
   "Cảm biến & cơ cấu chấp hành" bật/tắt đèn cửa, khóa cửa, van nước, bơm, điện trở, quạt, xà phòng.

**Nhiệt độ sấy**: thẻ "Chế độ" hiện nhiệt độ sấy (và nhiệt độ giặt) ngay khi chọn chế độ. Mặc định theo
chế độ: 15' = 75 °C, 45' = 70 °C, 90' = 65 °C, Chăn mền = 60 °C, Chỉ sấy = 70 °C. Chỉnh bằng hàng nút
"Sấy 50/60/70/80 °C" hoặc "Nhiệt sấy −5/+5 °C" (dải 40–80 °C, luôn dưới ngưỡng ngắt 85 °C).
Chỉnh được cả khi đang sấy, buồng sấy sẽ bám theo nhiệt mới. Chọn chế độ khác thì nhiệt về mặc định.
Cường độ Nhẹ trừ 10 °C, Mạnh cộng 5 °C; con số hiện trên thẻ đã tính sẵn phần này.

**Xà phòng**: chế độ có bước giặt bắt buộc phải bấm "Đã đổ xà phòng" trước khi chạy hoặc hẹn giờ; nếu chưa,
máy từ chối và cảnh báo. Xà phòng được dùng hết sau mỗi mẻ, mẻ sau phải đổ lại.

## 5. Logic nhúng được mô phỏng
- Điều khiển ON/OFF có trễ cho điện trở giặt (±0,5 °C) và điện trở sấy (±2 °C).
- Khóa cửa an toàn: khóa khi đang chạy, còn nước, hoặc buồng còn nóng trên 50 °C.
- Bảo vệ quá nhiệt: buồng sấy trên 85 °C thì ngắt điện trở và báo lỗi `OVERHEAT`.
- Báo lỗi nếu hết thời gian bước cấp nước mà chưa đủ nước, hoặc hết bước xả mà còn nước.
- Phát hiện lệch tải khi vắt (rung trên 8 mm/s) thì tự giảm tốc xuống 600 rpm.
- Sau khi dừng hoặc xóa lỗi: tự xả nước, làm nguội rồi mới về `IDLE`.

## 6. Giao tiếp MQTT
| Hướng | Topic | Nội dung |
|---|---|---|
| Thiết bị → CoreIoT | `v1/devices/me/telemetry` | state, state_vi, state_code, program, water_level, water_temp, drum_temp, humidity, cloth_moisture, motor_rpm, vibration, heater, fan, pump, inlet_valve, door_open, door_locked, led_mode, phase_code, plan_program, plan_total_min, plan_html, last_cmd_vi, last_cmd_result, last_cmd_ok, last_cmd_time, cmd_count, detergent_ok, detergent_vi, intensity, motor_load, rtc_time, rtc_date, timer_text, power_w, energy_kwh, water_used_l, load_kg, progress, remaining_min, fault_code, alarm, alarm_level, last_event |
| Thiết bị → CoreIoT | `v1/devices/me/attributes` | model, firmware, programs, drum_capacity_l |
| CoreIoT → Thiết bị | `v1/devices/me/rpc/request/+` | selectProgram, setDryTemp, addDetergent, start, pause, resume, stop, reset, openDoor, closeDoor, clearFault, setIntensity, setTimer, cancelTimer, simulateFault, getState |
| CoreIoT → Thiết bị | `v1/devices/me/attributes` | shared: washTemp, dryTemp, spinSpeed, timeScale |

Để giảm tải cho CoreIoT, chương trình chỉ gửi các trường **đã thay đổi**; mỗi 30 giây (và ngay sau khi
kết nối lại) gửi đủ mọi trường một lần. Khi mất mạng, tối đa 100 sự kiện gần nhất được giữ lại để gửi sau.

Shared attributes là tùy chọn: thêm trong tab **Attributes → Shared attributes** của thiết bị để đổi
nhiệt độ giặt/sấy, tốc độ vắt hoặc hệ số tua thời gian mà không cần sửa code.

Hẹn giờ theo giờ thực bằng RPC: `setTimer {"at": "21:30", "program": "normal45"}` (sửa *RPC method params* của nút).

## 7. Kiểm thử an toàn
```bash
python -m unittest -v test_washer_dryer.py
```
74 testcase gồm: hồi quy các bug đã sửa (đổi chế độ sau khi xong mẻ, hàng đợi sự kiện có giới hạn, rung khi đứng yên, xả an toàn kết thúc sớm), gửi telemetry chỉ phần thay đổi, phản hồi nút (in console, ghi bảng thông báo, báo lý do khi từ chối, cảm biến cập nhật ngay), chỉnh nhiệt độ sấy (đặt, tăng/giảm, chặn ngoài dải, chế độ không sấy, về mặc định khi đổi chế độ, đổi khi đang sấy), cả 6 chế độ chạy đúng từng phút theo kế hoạch, thời gian còn lại đếm ngược đúng,
chọn chế độ hiện kế hoạch trước khi chạy, bước hiện tại được tô sáng, chặn chạy/hẹn giờ khi chưa đổ
xà phòng, xà phòng dùng hết sau mỗi mẻ, chế độ chỉ sấy không cần xà phòng, thứ tự giai đoạn, 4 chế độ LED, khóa cửa (đang chạy,
tạm dừng, còn nóng, còn nước, lồng chưa dừng hẳn), quá nhiệt, chống đốt khô, timeout cấp/xả,
lệch tải, reset từ mọi trạng thái về an toàn, hẹn giờ (theo phút, theo giờ thực, giờ đã qua,
dữ liệu sai), cường độ, RPC với dữ liệu xấu, kẹp giá trị shared attribute.

## 8. Thiết bị thật (Yolo UNO) và mô phỏng mạch (Proteus)

Thư mục `firmware/` có hai bản firmware dùng **cùng máy trạng thái** với bản Python, dùng lại nguyên dashboard:

- **Yolo UNO (ESP32-S3)** — `firmware/yolo_uno/`: kết nối WiFi + MQTT tới CoreIoT, LED RGB trên mạch là đèn
  trạng thái, nút/relay gắn ngoài tùy chọn. Nạp sẵn file `bin/…merged.bin` rồi gõ WiFi + token qua Serial Monitor.
  Xem `YOLO_UNO_HUONG_DAN.md`.
- **Proteus 8 (Arduino Uno / ATmega328P)** — `firmware/proteus/`: file `.hex` nạp vào ATmega328P, LCD 16x2, 5 nút,
  công tắc cửa, LED, động cơ, còi, LM35. Muốn đưa lên CoreIoT thì dùng COMPIM + `bridge_proteus.py`.
  Xem `PROTEUS_HUONG_DAN.md`.
