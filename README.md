# SmartWasher STM32

Firmware mô phỏng máy giặt sấy thông minh trên STM32F103C6T6A. Dự án dùng STM32 HAL cho phần cứng, một lớp tương thích Arduino để tái sử dụng giao diện điều khiển và lõi điều khiển máy giặt dạng máy trạng thái hữu hạn (FSM). Dự án có thể mở bằng STM32CubeIDE và có sơ đồ mô phỏng Proteus trong `Washingmachine.pdsprj`.

## Chức năng

- Sáu chương trình: Nhanh 15, Thường 45, Đầy đủ 90, Chăn 120, Giặt 30 và Sấy 40.
- Các công đoạn được điều khiển theo FSM: chờ, cấp nước, giặt, xả, giũ, vắt, sấy, làm nguội, hoàn tất, tạm dừng, lỗi và hẹn giờ.
- Điều khiển van nước, bơm xả, điện trở nhiệt, quạt, động cơ PWM, còi và đèn trạng thái.
- Giao diện LCD 16x2, năm nút nhấn dùng chung một ngõ ADC, công tắc cửa, cảm biến nhiệt độ LM35 và UART.
- Theo dõi các giá trị mô phỏng như mực nước, nhiệt độ, độ ẩm, tốc độ lồng, độ rung, công suất, điện năng và lượng nước.
- Có kiểm tra cửa, khóa cửa theo trạng thái an toàn, phát hiện quá nhiệt, lỗi cấp nước, lỗi thoát nước và mở cửa khi đang khóa.
- Cho phép tiêm một số lỗi để mô phỏng và kiểm tra luồng phục hồi.

Đây là firmware mô phỏng theo mô hình trong mã nguồn. Các đầu ra được biểu diễn bằng GPIO/PWM; bản thân dự án không điều khiển trực tiếp một máy giặt gia dụng hoàn chỉnh.

## Kiến trúc phần mềm

```text
STM32F103C6
  main.c
    Khởi tạo HAL, clock, GPIO, ADC1, TIM3, USART1
    Vòng lặp chính gọi app_loop()
      |
      v
  arduino_compat.cpp
    Ánh xạ API Arduino sang STM32 HAL
    Serial -> USART1; analogRead nội bộ -> ADC1; analogWrite -> TIM3 CH1
    LCD HD44780 4 bit -> GPIO
      |
      v
  washer_app.cpp
    Đọc nút/cửa/lệnh UART, gọi FSM, cập nhật đầu ra, LCD và báo cáo
      |
      v
  washer_core.h
    Lõi FSM, bảng chương trình, quy tắc an toàn, mô hình vật lý và hàng đợi sự kiện
```

`washer_core.h` giữ logic nghiệp vụ tách khỏi ngoại vi. `washer_app.cpp` chuyển sự kiện phần cứng và lệnh người dùng thành lời gọi tới lõi, sau đó ánh xạ trạng thái của lõi ra thiết bị. `arduino_compat.cpp` cung cấp các hàm tương thích cần thiết trên STM32; đây không phải Arduino runtime đầy đủ.

### Chu kỳ xử lý

Trong `app_loop()`:

1. Mỗi 10 ms quét thang nút ADC và trạng thái cửa.
2. Đọc lệnh UART nếu có.
3. Gọi `WasherDryer::tick()` để cập nhật FSM và mô hình.
4. Cập nhật GPIO, PWM, đèn và còi.
5. Làm mới LCD theo chu kỳ 1 giây.
6. Đọc LM35, đẩy sự kiện và gửi báo cáo trạng thái theo chu kỳ 1 giây.

Thời gian mô phỏng được đặt cố định ở hệ số 60: một giây thực tương ứng 60 giây trong mô hình. Không dùng biến trở PA2 để thay đổi tốc độ ở phiên bản hiện tại.

## Chu trình và chương trình

| Mã | Chương trình | Các bước chính | Xà phòng |
|---:|---|---|---|
| 0 | Nhanh 15 | Cấp nước, giặt, xả, vắt, sấy, làm nguội | Có |
| 1 | Thường 45 | Giặt, xả, cấp nước, giũ, xả, vắt, sấy, làm nguội | Có |
| 2 | Đầy đủ 90 | Hai lần giũ, vắt, sấy và làm nguội | Có |
| 3 | Chăn 120 | Hai lần giũ, vắt, sấy và làm nguội | Có |
| 4 | Giặt 30 | Giặt, xả, giũ, xả và vắt | Có |
| 5 | Sấy 40 | Sấy và làm nguội | Không |

Tên và thời lượng hiển thị là tên chương trình trong firmware; thời gian chạy thực tế trong mô hình chịu ảnh hưởng bởi hệ số mô phỏng. Chương trình cần xà phòng sẽ từ chối bắt đầu nếu chưa ghi nhận thao tác thêm xà phòng.

## Phần cứng và ánh xạ chân

MCU cấu hình trong dự án là STM32F103C6T6A, nguồn tham chiếu ADC 3,3 V. Clock hệ thống dùng HSI 8 MHz, không dùng PLL. UART1 cấu hình 9600 baud, 8-N-1. TIM3 Channel 1 trên PA6 tạo PWM xấp xỉ 3,9 kHz với giá trị điều khiển 0–255.

| Chức năng | Chân STM32 | Ghi chú |
|---|---|---|
| Thang năm nút nhấn | PA0 / ADC1_IN0 | Nút được mã hóa theo mức điện áp; điện trở kéo lên 10 kΩ về 3,3 V |
| LM35 | PA1 / ADC1_IN1 | Đọc nhiệt độ môi trường khi máy không hoạt động |
| Biến trở | PA2 / ADC1_IN2 | Được khai báo, nhưng hiện không dùng để chỉnh tốc độ mô phỏng |
| Công tắc cửa | PA3 | Input pull-up; cửa đóng khi chân ở mức thấp |
| PWM động cơ | PA6 / TIM3_CH1 | Dùng làm tín hiệu điều khiển động cơ trong mô hình |
| UART1 TX/RX | PA9 / PA10 | 9600 baud, 8-N-1 |
| LCD RS, E | PB0, PB1 | Giao tiếp HD44780 4 bit |
| Van nước, bơm, điện trở, quạt | PB5, PB6, PB7, PB8 | Các đầu ra trạng thái |
| Còi | PB9 | Báo thao tác hoàn tất hoặc lỗi |
| LED xanh, LED đỏ | PB10, PB11 | Trạng thái máy và lỗi |
| LCD D4–D7 | PB12–PB15 | Giao tiếp HD44780 4 bit |

Thang nút PA0 được giải mã theo giá trị ADC: MODE, START, STOP, RESET, SOAP và không nhấn. Firmware chỉ nhận nút sau khi đã đọc được trạng thái không nhấn và yêu cầu mức đọc ổn định qua nhiều lần quét.

## Cấu trúc thư mục

```text
Core/
  Inc/       Khai báo ứng dụng, chân, HAL và lớp tương thích
  Src/       main.c, lớp tương thích và ứng dụng điều khiển
  Startup/   Mã khởi động STM32F103C6
Drivers/
  CMSIS/                 CMSIS và định nghĩa thiết bị ST
  STM32F1xx_HAL_Driver/   STM32 HAL
Proteus/                 Tài nguyên mô phỏng (nếu có)
Debug/                   Tệp đầu ra/cấu hình build Debug
Release/                 Tệp đầu ra/cấu hình build Release
SmartWasher_STM32.ioc    Cấu hình STM32CubeMX
Washingmachine.pdsprj    Dự án Proteus
STM32F103C6TX_FLASH.ld   Linker script
```

Các tệp `Debug/` và `Release/` hiện có thể chứa đầu ra build đã sinh. Có thể build lại từ cấu hình dự án trong STM32CubeIDE.

## Mở và build

1. Cài STM32CubeIDE với toolchain GNU Arm (`arm-none-eabi-gcc` và `arm-none-eabi-g++`). Dự án được cấu hình cho STM32F103C6Tx và dùng STM32F1 HAL/CMSIS đi kèm.
2. Trong STM32CubeIDE, chọn **File > Import > Existing Projects into Workspace**, trỏ tới thư mục chứa `.project` và `.cproject`.
3. Chọn cấu hình `Debug` hoặc `Release`, sau đó chọn **Build Project**.
4. Tệp firmware được tạo trong thư mục cấu hình tương ứng, ví dụ `Debug/SmartWasher_STM32.elf` hoặc `Release/SmartWasher_STM32.elf`; định dạng `.hex` có trong các đầu ra Release hiện tại.
5. Mở `Washingmachine.pdsprj` bằng Proteus nếu muốn chạy mô phỏng mạch.

Cấu hình clock và ngoại vi cũng được lưu trong `SmartWasher_STM32.ioc`. Nếu thay đổi cấu hình bằng CubeMX, hãy rà soát các vùng mã người dùng và ánh xạ chân trước khi build lại.

## Điều khiển bằng nút

| Nút | Tác vụ |
|---|---|
| MODE | Chuyển tuần tự qua sáu chương trình |
| START | Bắt đầu chương trình đã chọn hoặc tiếp tục sau STOP |
| STOP | Tạm dừng và giữ tiến trình hiện tại |
| RESET | Hủy mẻ sau STOP hoặc xử lý trạng thái lỗi theo logic firmware |
| SOAP | Ghi nhận đã thêm xà phòng |

Cửa phải đóng để bắt đầu hoặc tiếp tục chu trình. Nếu cửa bị mở trong khi đang khóa, firmware báo lỗi cửa. RESET sau STOP dùng để hủy mẻ; thao tác dừng giữa chu trình giữ lại trạng thái cho tới khi tiếp tục hoặc reset.

## Điều khiển qua UART

Mở terminal nối USART1 ở 9600 baud, 8-N-1. Mỗi lệnh kết thúc bằng Enter. Lệnh không phân biệt chữ hoa/chữ thường không được đảm bảo; nên nhập theo chữ thường như sau:

| Lệnh | Tác dụng |
|---|---|
| `select 0` … `select 5` | Chọn chương trình |
| `start` hoặc `start 0` … `start 5` | Bắt đầu chương trình đã chọn hoặc chương trình chỉ định |
| `detergent` | Ghi nhận đã thêm xà phòng |
| `pause` | Tạm dừng chu trình |
| `resume` | Tiếp tục chu trình đang tạm dừng |
| `stop` | Dừng giữ nguyên tiến trình; `start` để chạy tiếp |
| `reset` | Hủy mẻ sau STOP hoặc xử lý lỗi theo trạng thái hiện tại |
| `open`, `close` | Mô phỏng trạng thái cửa qua lệnh |
| `clear` | Xóa lỗi và bắt đầu quy trình phục hồi an toàn nếu cần |
| `intensity 1` … `intensity 3` | Chọn cường độ |
| `drytemp 40` … `drytemp 80` | Đặt nhiệt độ sấy cho chương trình có công đoạn sấy |
| `timer <phút>` | Hẹn giờ bắt đầu theo số phút |
| `cancel` | Hủy hẹn giờ |
| `fault 0\|1\|2\|4\|8\|16` | Tắt hoặc tiêm lỗi mô phỏng: quá nhiệt, không có nước, nghẽn xả, lệch tải hoặc cửa mở |
| `get` | Yêu cầu gửi lại trạng thái/cấu hình |
| `diag` | In thông tin chẩn đoán ADC, nguồn, cửa và nút |
| `help` | In danh sách lệnh |
| `iot` hoặc `iot 1` | Chuyển sang định dạng UART cho bridge; `iot 0` quay về dạng Virtual Terminal |

Ở chế độ Virtual Terminal, firmware in trạng thái và thông báo dễ đọc. Chế độ `iot` phát các dòng `T:`, `E:` và `R:` để bridge đọc; định dạng trường `T:` được cố định trong `washer_app.cpp`. Lệnh `timer` hiện dùng thời lượng phút; hẹn giờ theo giờ thực cần nguồn clock/RTC, hiện không được khởi tạo trên bo mạch này.

## Lưu ý mô phỏng và chẩn đoán

- Nối đúng VDDA/nguồn tham chiếu ADC 3,3 V. Nếu ADC không đọc được, LCD và `diag` báo lỗi ADC.
- PA0 cần có điện trở kéo lên 10 kΩ về 3,3 V và thang điện trở nút theo sơ đồ; lúc khởi động firmware chờ thấy trạng thái không nhấn để kích hoạt nhận nút.
- Công tắc cửa dùng pull-up nội, đóng cửa bằng cách kéo PA3 xuống GND.
- Tốc độ mô phỏng được cố định trong `SIMULATION_TIME_SCALE` ở `washer_app.cpp`.
- `fault` là lệnh tiêm lỗi phục vụ mô phỏng, không thay thế cơ chế bảo vệ phần cứng.

## Thành phần chính

- `Core/Src/main.c`: khởi tạo HAL, clock HSI, GPIO, ADC1, TIM3 PWM và USART1; gọi `app_setup()` / `app_loop()`.
- `Core/Src/arduino_compat.cpp`: ánh xạ GPIO, ADC, PWM, UART ngắt và LCD HD44780 sang HAL.
- `Core/Src/washer_app.cpp`: quét đầu vào, xử lý lệnh, cập nhật đầu ra, LCD và báo cáo trạng thái.
- `Core/Inc/washer_core.h`: FSM, chương trình giặt, mô hình vật lý, liên động an toàn và sự kiện.
- `Core/Inc/main.h`: ánh xạ các chân STM32.
- `SmartWasher_STM32.ioc`: cấu hình CubeMX.
- `STM32F103C6TX_FLASH.ld`: cấu hình linker cho bộ nhớ MCU.
- `Washingmachine.pdsprj`: dự án mạch Proteus.
