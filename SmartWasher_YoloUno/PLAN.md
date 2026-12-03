# Plan: chạy máy giặt sấy trên Yolo UNO (ESP32-S3-WROOM-1) + CoreIoT

Lập 01/12/2026. Bản 2: cập nhật theo phần cứng thật (2 mạch đèn 3 màu, 2 mạch 2 nút, LCD I2C).

## 0. Mục tiêu

Yolo UNO chạy đủ 6 chế độ, điều khiển được bằng nút trên mạch và dashboard CoreIoT có sẵn; đèn báo trạng thái cơ cấu chấp hành, LCD hiện thông tin máy.

## 1. Phần cứng và gán chân

GPIO lấy từ `pins_arduino.h` của gói OhStem 3.1.3 (A0=1, A1=2, A2=3, A3=4, D3=6, D4=7, D5=8, D6=9, SDA=11, SCL=12).

| Cổng Grove | Module | Chức năng |
|---|---|---|
| A1-A0 (GPIO 2, 1) | Đèn 3 màu #1 | Xanh lá = cấp nước (`inlet_valve`), Vàng = xả nước (`pump`), Đỏ = gia nhiệt (`heater`) |
| A3-A2 (GPIO 4, 3) | Đèn 3 màu #2 | Xanh lá = hoạt động bình thường, Vàng = đang sấy, Đỏ = lỗi |
| D4-D3 (GPIO 7, 6) | 2 nút #1 | Nút 1 = đổi chế độ, Nút 2 = Start; nhấn cả 2 = đã đổ xà phòng |
| D6-D5 (GPIO 9, 8) | 2 nút #2 | Nút 1 = Stop, Nút 2 = Reset |
| I2C4 (SDA 11, SCL 12) | LCD 16x2 I2C | Hiển thị trạng thái |

Bỏ so với firmware gốc: còi, quạt, công tắc cửa (cửa điều khiển từ dashboard). LED RGB trên mạch (GPIO45) và LED D13 (kết nối CoreIoT) giữ nguyên.

### Cách đèn hoạt động (theo logic có sẵn trong code)

**Đèn #1** (bật theo biến cơ cấu chấp hành của `washer_core.h`):

| Đèn | Sáng khi | Bước điển hình |
|---|---|---|
| Xanh lá | `inlet_valve` | Cấp nước |
| Vàng | `pump` | Xả nước, Vắt (bơm chạy trong lúc vắt) |
| Đỏ | `heater` | Giặt (đun nước, bật/tắt theo nhiệt), Sấy |

Các biến này gần như không trùng nhau, trừ khi sấy (chỉ có Đỏ). Nếu module chỉ sáng được 1 đèn một lúc thì vẫn đủ.

**Đèn #2** (theo `ledMode()` và trạng thái):

| Trạng thái | Đèn |
|---|---|
| Sẵn sàng / tạm dừng / xong / chờ hẹn giờ | Xanh sáng đứng |
| Đang chạy (trừ sấy) | Xanh nháy 1 Hz |
| Đang sấy hoặc làm nguội | Vàng sáng |
| Lỗi | Đỏ nháy 2 Hz |

### Nút

| Thao tác | Lệnh |
|---|---|
| Nút đổi chế độ | `selectProgram` chế độ kế tiếp (vòng 6 chế độ) |
| Start | Sẵn sàng → `start`; đang chạy → `pause`; tạm dừng → `resume` (giữ như firmware gốc) |
| Nhấn đồng thời đổi chế độ + Start | `addDetergent` |
| Stop | `stop` |
| Reset | đang lỗi → `clearFault`, còn lại → `reset` |

Xử lý nhấn đồng thời: lệnh của nút #1 chỉ thực hiện **khi thả nút**. Nếu trong lúc giữ có lúc cả 2 nút cùng được nhấn thì chỉ chạy `addDetergent`, bỏ lệnh đơn. Chống dội 30 ms; nút chỉ có hiệu lực sau khi đã thấy ở trạng thái nhả (giữ logic an toàn của bản gốc).

### LCD (ASCII không dấu, cập nhật 1 s, port từ `updateLcd()` của bản STM32)

- Dòng 1: `THUONG 45 45p` khi nghỉ; `GIAT    12:34` (bước + thời gian còn lại) khi chạy; `HEN GIO 30 phut` khi chờ.
- Dòng 2 xoay vòng 3 trang: nhiệt sấy + cường độ / mực nước + rpm / nhiệt nước + nhiệt buồng. Ưu tiên hiện `LOI:QUA NHIET`, `CHUA DO XA PHONG`, `HOAN TAT - XONG!`, `LECH TAI 600rpm`.
- Khi khởi động: hiện IP WiFi và trạng thái CoreIoT vài giây.

## 2. Những điểm chưa chắc chắn (kiểm ở Giai đoạn 2)

| # | Điểm | Cách kiểm |
|---|---|---|
| U1 | Mạch đèn 3 màu dùng 2 chân tín hiệu cho 3 đèn, nên có thể mã hóa theo tổ hợp (ví dụ 01/10/11) và chỉ sáng được 1 đèn mỗi lúc. Chưa biết tổ hợp nào ra màu nào | Sketch thử 4 tổ hợp, ghi lại bảng |
| U2 | Trong mỗi mạch 2 nút, chân nào là nút 1, nút 2; nhấn là LOW hay HIGH | Sketch in mức 4 chân |
| U3 | Địa chỉ I2C của LCD (thường 0x27, 0x3F hoặc 0x21) | I2C scan |
| U4 | Dung lượng flash (file board ghi 8 MB, OhStem mặc định 4 MB) | `esptool flash_id` |

Mọi số chân và tổ hợp màu sẽ gom vào `board_pins.h` để chỉ sửa ở một chỗ.

## 3. Kết quả rà soát code (giữ từ bản 1)

- Lõi C++ mới nhất khớp Python 17/17 kịch bản; telemetry/RPC khớp 10/10; hẹn giờ theo giờ thực đúng.
- Firmware gốc không build được bằng PlatformIO (thiếu D2…D11); build được sau khi thêm `board_pins.h` (RAM 20,3 %, Flash 23,3 %).
- P2: `mqttConnect()` chặn `loop()` tới 15 s khi không tới được server → nút, đèn, LCD đứng. Nay có nút và LCD nên phải sửa (Giai đoạn 5).
- P5: gửi telemetry lỗi thì mất sự kiện đã lấy khỏi hàng đợi. Chấp nhận cho demo.
- P6: access token đang ghi thẳng trong `washer_dryer_sim.py`. Không ghi token vào firmware; cấu hình qua Serial.

## 4. Các bước thực hiện

### Giai đoạn 1: Tạo project (30 phút)

```
SmartWasher_YoloUno/
  platformio.ini
  boards/yolo_uno.json   <- từ CO3091-Project/boards
  src/main.cpp           <- WasherDryer_YoloUno.ino (zip, 03_YoloUno)
  src/wd_app.h, src/wd_text_vi.h   <- từ zip
  src/washer_core.h      <- bản mới nhất từ SmartWasher_STM32/Core/Inc
  src/board_pins.h       <- chân theo mục 1
  src/hw_io.h            <- đèn, nút, LCD (mới)
  test/hw_probe/         <- sketch kiểm U1–U3
```

`platformio.ini`:

```ini
[env:yolo_uno]
platform = espressif32@6.12.0
board = yolo_uno
framework = arduino
monitor_speed = 115200
build_flags = -D ARDUINO_USB_MODE=1 -D ARDUINO_USB_CDC_ON_BOOT=1 -Wall
lib_deps =
    bblanchon/ArduinoJson@7.4.3
    knolleary/PubSubClient@2.8.0
    marcoschwartz/LiquidCrystal_I2C@1.1.4
monitor_filters = send_on_enter
monitor_echo = yes

[env:probe]
extends = env:yolo_uno
build_src_filter = -<*> +<../test/hw_probe/>
```

**Đạt khi:** `pio run` báo SUCCESS cho cả hai env.

### Giai đoạn 2: Dò phần cứng (30 phút)

Nạp sẽ ghi đè chương trình đang có trên mạch.

1. `pio device list` tìm cổng (không nhận thì giữ BOOT khi cắm). Đọc flash: `pio pkg exec -p tool-esptoolpy -- esptool.py --port COMx flash_id`. Nếu 4 MB: trong file board đổi `partitions` = `default.csv`, `flash_size` = `4MB`, `maximum_size` = `4194304`.
2. `pio run -e probe -t upload && pio device monitor`. Sketch probe:
   - Quét I2C, in địa chỉ LCD, ghi thử "HELLO".
   - Với mỗi mạch đèn: lần lượt xuất tổ hợp 00, 01, 10, 11 (mỗi tổ hợp 2 s), in tổ hợp ra Serial để ghi màu nhìn thấy.
   - In mức 4 chân nút mỗi khi đổi, để biết nút nào ở chân nào.
3. Ghi kết quả vào `board_pins.h`.

**Đạt khi:** biết địa chỉ LCD, bảng tổ hợp → màu của 2 mạch đèn, chân của 4 nút.

### Giai đoạn 3: Viết `hw_io.h` và sửa `main.cpp` (2 giờ)

1. Xóa phần `USE_EXTERNAL_IO` / `USE_DOOR_SWITCH` cũ (D2…D11, còi).
2. `setLight(module, color)`: viết theo bảng U1 (tổ hợp hoặc từng chân).
3. `updateOutputs()`: đèn #1, #2 theo bảng mục 1; giữ LED RGB và D13.
4. `scanButtons()`: logic nhấn đơn / nhấn đồng thời ở mục 1, gọi `rpcLocal()` có sẵn để lệnh từ nút cũng hiện trên dashboard.
5. `updateLcd()`: port từ [washer_app.cpp:522](../SmartWasher_STM32/Core/Src/washer_app.cpp#L522), đổi `Line`/PROGMEM sang `snprintf`; chỉ ghi lại LCD khi nội dung đổi (I2C chậm).
6. Build lại, rồi chạy lại 2 bộ test so sánh trên máy tính (lõi không đổi nên phải vẫn khớp).

**Đạt khi:** build OK; test so sánh 17/17 và 10/10.

### Giai đoạn 4: Chạy offline + CoreIoT (1 giờ)

1. Nạp, mở Serial Monitor. Chưa nhập WiFi: dùng nút chạy `quick15` (đổi chế độ tới NHANH 15 → nhấn cả 2 nút → Start). Mẻ xong sau ~45 s.
2. Tạo thiết bị CoreIoT tên bắt đầu bằng `WasherDryer`; tắt `washer_dryer_sim.py`.
3. Serial: `wifi TEN|MATKHAU`, `token XXX`, `restart`, `config` (WiFi 2,4 GHz).
4. Import `washer_dryer_dashboard.json`.

**Đạt khi:** LED D13 sáng đứng; bấm nút trên mạch thì dashboard cập nhật; bấm nút trên dashboard thì đèn/LCD đổi.

### Giai đoạn 5: Sửa P2 (1 giờ)

1. Đo trước: đặt `COREIOT_HOST` thành `10.255.255.1`, bấm nút và xem LCD/đèn có đứng không.
2. Sửa tối thiểu: `mqtt.setSocketTimeout(3)` và khi lỗi đặt `nextMqttTry = millis() + 30000`.
3. Nếu vẫn thấy đứng rõ: chuyển MQTT sang task FreeRTOS riêng ở core 0, khóa `machine`/`app` bằng mutex; nút, đèn, LCD ở `loop()`.
4. Trả host về `app.coreiot.io`.

**Đạt khi:** mất server mà nút, đèn, LCD vẫn phản hồi; có mạng lại thì tự kết nối.

### Giai đoạn 6: Nghiệm thu (1–2 giờ)

Tốc độ ×20: 1 phút mô phỏng = 3 s thực.

**6 chế độ** (chạy bằng nút trên mạch ít nhất một lần):

| Chế độ | Thời gian thực | Đèn #1 lần lượt | Đèn #2 |
|---|---|---|---|
| `quick15` | 45 s | Xanh → Đỏ (đun) → Vàng (xả, vắt) → Đỏ (sấy) | Xanh nháy → Vàng (sấy, nguội) → Xanh đứng |
| `normal45` | 2 ph 15 s | thêm 1 lần cấp nước/giũ/xả | như trên |
| `full90` | 4 ph 30 s | thêm 2 lần giũ | như trên |
| `blanket120` | 6 ph | như `full90` | như trên |
| `wash30` | 1 ph 30 s | không có pha sấy | không bật Vàng |
| `dry40` | 2 ph | chỉ Đỏ | Vàng suốt; không cần xà phòng |

**Chức năng:**

| # | Thao tác | Kết quả mong đợi |
|---|---|---|
| 1 | Nút Start ở `normal45` khi chưa đổ xà phòng | Từ chối; LCD `CHUA DO XA PHONG` |
| 2 | Nhấn cả 2 nút #1 | Chỉ ghi "Đã đổ xà phòng", không đổi chế độ, không start |
| 3 | Start khi đang chạy, rồi Start lần nữa | Tạm dừng (Xanh đứng, thời gian đứng yên), rồi chạy tiếp |
| 4 | Stop khi đang giặt | Vàng (xả), về Sẵn sàng |
| 5 | Reset khi đang sấy | Làm nguội rồi về Sẵn sàng |
| 6 | Dashboard "Mở cửa" khi đang chạy | Từ chối, cửa khóa |
| 7 | `dry40`: sấy 60, +5, rồi 95 | 60, 65, từ chối |
| 8 | Cường độ Nhẹ rồi Mạnh với `normal45` | Sấy 60 °C rồi 75 °C; không đổi được khi chạy |
| 9 | Hẹn 30 phút; thử lại và Hủy | Tự chạy sau 90 s; Hủy về Sẵn sàng |
| 10 | Serial `setTimer {"at":"HH:MM"}` | Chạy đúng giờ |
| 11 | Giả lập mất nước rồi Start | Lỗi `FILL_TIMEOUT`: Đỏ #2 nháy, LCD `LOI:KHONG CO NUOC` |
| 12 | Giả lập nghẽn xả | Lỗi `DRAIN_BLOCKED` |
| 13 | `dry40` + giả lập quá nhiệt | Lỗi `OVERHEAT`, Đỏ #1 tắt |
| 14 | Lỗi bất kỳ → nút Reset trên mạch | Xóa lỗi, xả/làm nguội, về Sẵn sàng |
| 15 | Giả lập mở cửa; dashboard Đóng cửa; Xóa lỗi | Lỗi `DOOR_OPEN`, phục hồi an toàn |
| 16 | `normal45` + lệch tải khi vắt | LCD `LECH TAI 600rpm` |
| 17 | Shared attribute `timeScale` = 60 | Mẻ nhanh gấp 3 |
| 18 | Tắt WiFi khi đang chạy rồi bật lại | Mẻ, nút, LCD vẫn chạy; sự kiện gửi bù (tối đa 40) |
| 19 | Cấp nguồn bằng adapter, không mở Serial | Chạy bình thường |

Sau mục 16 bấm "Tắt giả lập lỗi"; sau mục 17 xóa shared attribute trên CoreIoT rồi khởi động lại mạch.

## 5. Ngoài phạm vi

Cảm biến nhiệt thật (nhiệt môi trường cố định 28 °C), còi, công tắc cửa, tải 220 V, bản Proteus.

## 6. Tiêu chí hoàn thành

6/6 chế độ đúng trình tự đèn và thời gian; mục 1–19 đạt; P2 đã xử lý; test so sánh vẫn khớp; token không nằm trong mã nguồn.
