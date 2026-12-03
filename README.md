# Smart Washer Dryer System - BTL CO3053 GR5

Dự án mô phỏng và điều khiển máy giặt sấy thông minh bằng ba bản triển khai: firmware STM32F103 cho mạch Proteus, firmware ESP32-S3 trên Yolo UNO có kết nối CoreIoT, và mô phỏng Python kết nối cùng dashboard CoreIoT.

Các bản triển khai giữ cùng mô hình chương trình giặt, trạng thái, lệnh điều khiển và quy tắc an toàn ở mức nghiệp vụ. Chúng có lớp phần cứng và cách kết nối riêng; mô phỏng Python là một thiết bị MQTT độc lập, không phải tiến trình chạy bên trong firmware STM32 hoặc Yolo UNO.

## Kiến trúc tổng thể

```text
                         +---------------------------+
                         | CoreIoT Dashboard         |
                         | washer_dryer_dashboard   |
                         +-------------+-------------+
                                       |
                            MQTT RPC / telemetry
                         +-------------+-------------+
                         |                           |
             +-----------v----------+   +------------v-----------+
             | Yolo UNO ESP32-S3    |   | Python CoreIoT         |
             | WiFi + MQTT          |   | simulator               |
             | main.cpp             |   | washer_dryer_sim.py     |
             | hw_io.h              |   | Python state model      |
             | wd_app.h             |   +------------------------+
             | washer_core.h        |
             +-----------+----------+
                         |
                  GPIO / I2C / buttons
                         |
             LEDs, LCD, physical controls

             +------------------------+
             | STM32F103C6 firmware   |
             | main.c + STM32 HAL     |
             | arduino_compat.cpp     |
             | washer_app.cpp         |
             | washer_core.h          |
             +-----------+------------+
                         |
              Proteus circuit / peripherals
```

Yolo UNO and Python each connect to CoreIoT through the MQTT Device API and can use the dashboard contract. They are alternative implementations of the connected device. The STM32 project is a separate HAL-based embedded/Proteus implementation; it does not itself establish the WiFi/MQTT connection described for Yolo UNO.

### Luồng lệnh và dữ liệu

- Trên Yolo UNO, nút vật lý và RPC từ dashboard đều đi qua bộ xử lý lệnh trong `wd_app.h`. Bộ xử lý gọi lõi `WasherDryer` trong `washer_core.h`; `hw_io.h` đưa trạng thái lõi ra đèn và LCD.
- Firmware Yolo UNO gửi telemetry lên `v1/devices/me/telemetry`, nhận RPC tại `v1/devices/me/rpc/request/+`, trả kết quả tại `v1/devices/me/rpc/response/{id}`, và trao đổi shared attributes qua MQTT.
- Mô phỏng `04_CoreIoT/washer_dryer_sim.py` chạy state model Python của riêng nó, nhận cùng nhóm lệnh RPC và gửi các trường telemetry cho dashboard.
- Trên STM32, `main.c` khởi tạo HAL và gọi `app_setup()`/`app_loop()`. `arduino_compat.cpp` ánh xạ các API phần cứng cần thiết; `washer_app.cpp` xử lý giao diện và `washer_core.h` giữ logic chu trình.

## Các phần của dự án

| Thư mục/tệp | Vai trò |
|---|---|
| `SmartWasher_STM32/` | Firmware STM32F103C6T6A, cấu hình STM32CubeIDE/CubeMX, HAL/CMSIS và mạch Proteus |
| `SmartWasher_YoloUno/` | Firmware Arduino framework cho Yolo UNO (ESP32-S3), kết nối WiFi/MQTT và điều khiển nút, đèn, LCD |
| `04_CoreIoT/washer_dryer_sim.py` | Mô phỏng máy giặt sấy bằng Python, có chế độ offline và kết nối MQTT tới CoreIoT |
| `04_CoreIoT/washer_dryer_dashboard.json` | Dashboard CoreIoT để import |
| `04_CoreIoT/HUONG_DAN.md` | Hướng dẫn cấu hình thiết bị, chạy mô phỏng và import dashboard |
| `04_CoreIoT/test_washer_dryer.py` | Bộ kiểm thử state model Python |
| `SmartWasher_YoloUno/PLAN.md` | Ghi chú phần cứng, ánh xạ chân và quy trình kiểm tra Yolo UNO |
| `Link video demo BTL-GR5.docx` | Tài liệu liên kết video demo |
| `SWMthuyettrinh.pptx .pptx` | Tệp thuyết trình được cung cấp cùng dự án |

## Mô hình máy giặt sấy

Các lõi điều khiển mô tả sáu chương trình:

| Mã | Chương trình | Thời lượng danh nghĩa | Xà phòng |
|---:|---|---:|---|
| 0 | Nhanh 15 | 15 phút | Cần |
| 1 | Thường 45 | 45 phút | Cần |
| 2 | Kỹ 90 | 90 phút | Cần |
| 3 | Chăn mền 120 | 120 phút | Cần |
| 4 | Giặt 30 | 30 phút | Cần |
| 5 | Sấy 40 | 40 phút | Không cần |

FSM gồm `IDLE`, `WAITING`, `FILLING`, `WASHING`, `DRAINING`, `RINSING`, `SPINNING`, `DRYING`, `COOLING`, `PAUSED`, `DONE` và `FAULT`. Các chương trình đi qua các bước đã định nghĩa trong lõi; trạng thái tạm dừng lưu bước trước đó để tiếp tục. Dừng, reset và xóa lỗi có xử lý riêng theo trạng thái hiện tại.

Logic mô phỏng theo dõi mực nước, nhiệt độ nước và lồng, độ ẩm, độ ẩm quần áo, tốc độ động cơ, rung, tải, công suất, điện năng và lượng nước. Các liên động chính gồm yêu cầu cửa đóng khi chạy, khóa cửa khi chu trình hoặc điều kiện an toàn yêu cầu, giới hạn nhiệt độ sấy, phát hiện timeout cấp/xả và phản ứng khi cửa mở lúc đang khóa. Chế độ lỗi mô phỏng phục vụ kiểm tra logic, không thay thế mạch bảo vệ phần cứng.

Cài đặt thời gian khác nhau theo nền tảng: STM32 đặt hệ số mô phỏng trong `washer_app.cpp`; Yolo UNO mặc định hệ số 20; mô phỏng Python mặc định hệ số 20 và có thể ghi đè bằng `--scale` hoặc shared attribute `timeScale`.

## SmartWasher STM32

Dự án dùng MCU STM32F103C6T6A, STM32 HAL/CMSIS, build system của STM32CubeIDE và cấu hình trong `SmartWasher_STM32/SmartWasher_STM32.ioc`.

- `Core/Src/main.c`: khởi tạo clock HSI 8 MHz, GPIO, ADC1, TIM3 PWM và USART1; sau đó chạy `app_loop()`.
- `Core/Src/arduino_compat.cpp`: ánh xạ GPIO, ADC, PWM, UART và LCD HD44780 4-bit sang HAL.
- `Core/Src/washer_app.cpp`: đọc nút/cửa/lệnh serial, gọi FSM và cập nhật đầu ra, LCD, báo cáo trạng thái.
- `Core/Inc/washer_core.h`: state machine, bảng chương trình, mô hình và quy tắc an toàn.
- `Washingmachine.pdsprj`: mạch Proteus.

Trong STM32, USART1 chạy 9600 baud, ADC dùng VDDA 3,3 V, động cơ mô phỏng dùng TIM3_CH1 trên PA6. Các nhãn chân chi tiết nằm trong `SmartWasher_STM32/Core/Inc/main.h`. Mở thư mục dự án bằng **File > Import > Existing Projects into Workspace** trong STM32CubeIDE, sau đó build cấu hình `Debug` hoặc `Release`. Có thể mở `Washingmachine.pdsprj` bằng Proteus để chạy mạch mô phỏng.

## SmartWasher Yolo UNO

Firmware Yolo UNO chạy trên ESP32-S3 với Arduino framework. Cấu hình build nằm trong `SmartWasher_YoloUno/platformio.ini`; board definition riêng nằm trong `SmartWasher_YoloUno/boards/yolo_uno.json`. Các lớp chính:

- `src/washer_core.h`: state machine và logic nghiệp vụ C++.
- `src/wd_app.h`: chuyển lệnh RPC thành thao tác FSM, định dạng telemetry và sự kiện.
- `src/wd_text_vi.h`: nhãn trạng thái, chương trình và thông báo tiếng Việt.
- `src/main.cpp`: vòng lặp, WiFi, MQTT, thời gian NTP, cấu hình NVS và giao tiếp Serial.
- `src/board_pins.h`, `src/hw_io.h`: ánh xạ chân, nút, đèn chỉ thị và LCD I2C.

Phần cứng theo `PLAN.md`: hai module đèn ba màu biểu diễn đầu ra/chế độ; hai cụm nút điều khiển chế độ, Start, Stop, Reset và thao tác thêm xà phòng; LCD 16x2 kết nối I2C. Đây là các chỉ báo và giao diện của mô hình. Không nối trực tiếp đầu ra GPIO với tải điện lưới.

### Build và nạp Yolo UNO

Cài PlatformIO Core hoặc PlatformIO IDE, sau đó từ thư mục `SmartWasher_YoloUno` chạy:

```bash
pio run -e yolo_uno
pio run -e yolo_uno -t upload
pio device monitor -b 115200
```

Môi trường `probe` trong `platformio.ini` dùng cho sketch kiểm tra chân phần cứng (`test/hw_probe`), không phải firmware máy giặt.

Serial Monitor dùng 115200 baud và kết thúc lệnh bằng newline. Cấu hình WiFi 2,4 GHz và access token qua các lệnh:

```text
wifi <SSID>|<PASSWORD>
token <ACCESS_TOKEN>
config
restart
```

Yolo UNO lưu cấu hình trong NVS để dùng lại sau khi khởi động. Các giá trị mặc định WiFi và token trong mã nguồn đã để trống; không commit thông tin thật vào firmware hoặc Git. Trạng thái kết nối CoreIoT được biểu diễn riêng với trạng thái chu trình.

## Mô phỏng CoreIoT bằng Python

`04_CoreIoT/washer_dryer_sim.py` mô phỏng state machine trên máy tính và kết nối như một MQTT device. Cài Python 3 và thư viện:

```bash
python -m pip install paho-mqtt
```

Tạo device trên CoreIoT với tên bắt đầu bằng `WasherDryer`, lấy access token của device, rồi chạy từ thư mục `04_CoreIoT`:

```bash
python washer_dryer_sim.py --token <ACCESS_TOKEN>
```

Có thể truyền token qua biến môi trường `COREIOT_TOKEN` thay cho đối số. Không lưu token thật vào mã nguồn. Một số chế độ khác:

```bash
python washer_dryer_sim.py --auto
python washer_dryer_sim.py --auto normal45 --scale 20
python washer_dryer_sim.py --offline
```

`--auto` tự ghi nhận xà phòng và chạy chương trình demo; `--offline` chạy mô phỏng mà không kết nối broker; `--scale` đặt hệ số thời gian. `--host` và `--port` cho phép ghi đè máy chủ MQTT. Hướng dẫn chi tiết nằm trong `04_CoreIoT/HUONG_DAN.md`.

Import `04_CoreIoT/washer_dryer_dashboard.json` vào mục Dashboards của CoreIoT và gán alias thiết bị tới device `WasherDryer`. Dashboard hiển thị trạng thái, bước, tiến độ, cảm biến mô phỏng, cảnh báo, sự kiện và các nút RPC.

### MQTT API

Các ứng dụng dùng MQTT Device API tương thích ThingsBoard/CoreIoT:

| Hướng | Topic | Nội dung |
|---|---|---|
| Thiết bị tới CoreIoT | `v1/devices/me/telemetry` | Trạng thái FSM, chương trình, cảm biến, đầu ra, tiến độ và sự kiện |
| Thiết bị tới CoreIoT | `v1/devices/me/attributes` | Thông tin model/firmware và thuộc tính thiết bị |
| CoreIoT tới thiết bị | `v1/devices/me/rpc/request/+` | Lệnh dashboard; thiết bị trả lời tại `v1/devices/me/rpc/response/{id}` |
| Hai chiều | `v1/devices/me/attributes` | Shared attributes như `washTemp`, `dryTemp`, `spinSpeed`, `timeScale` |

Nhóm RPC gồm chọn chương trình, thêm xà phòng, bắt đầu/tạm dừng/tiếp tục/dừng/reset, đặt nhiệt độ sấy và cường độ, hẹn giờ, đóng/mở cửa, xóa lỗi, tiêm lỗi mô phỏng và lấy trạng thái. Tên hàm và kiểm tra tham số được định nghĩa trong `wd_app.h` và `washer_dryer_sim.py`; dashboard cần dùng đúng hợp đồng đó.

## Kiểm thử

Các lệnh sau chạy kiểm thử state model Python và build firmware Yolo UNO:

```bash
cd 04_CoreIoT
python -m unittest -v test_washer_dryer.py
cd ../SmartWasher_YoloUno
pio run -e yolo_uno
```

Firmware STM32 được build từ STM32CubeIDE. Mạch Proteus và phần cứng Yolo UNO cần được kiểm tra riêng theo đúng ánh xạ chân trong dự án.

## Bảo mật cấu hình

Không đưa mật khẩu WiFi, access token CoreIoT hoặc dữ liệu đăng nhập cá nhân vào Git. Mã Yolo UNO trong repo để trống giá trị cấu hình mặc định; nhập cấu hình trên Serial Monitor để lưu vào NVS. Mô phỏng Python nhận token từ đối số `--token` hoặc biến môi trường `COREIOT_TOKEN`. Nếu token hoặc mật khẩu đã từng được commit hay chia sẻ, hãy thu hồi hoặc đổi thông tin đó trên dịch vụ tương ứng.