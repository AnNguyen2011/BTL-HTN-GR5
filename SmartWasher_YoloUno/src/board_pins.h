// board_pins.h - chân Yolo UNO (ESP32-S3) theo cách nối thực tế.
// GPIO lấy từ pins_arduino.h của gói OhStem 3.1.3. Các mục đánh dấu [DÒ] cần xác nhận bằng env "probe".
#pragma once
#include <Arduino.h>

// File board dùng variant m5stack_atoms3 nên LED_BUILTIN sai -> đặt lại theo Yolo UNO
#undef LED_BUILTIN
#define LED_BUILTIN 48            // D13: trạng thái kết nối CoreIoT
#ifndef RGB_LED
#define RGB_LED 45                // LED RGB trên mạch
#endif

// ---- Mạch đèn 3 màu: 2 chân tín hiệu cho mỗi mạch
const uint8_t L1_PIN_A = 1, L1_PIN_B = 2;   // cổng A1-A0: đèn #1 (cấp nước / xả / gia nhiệt)
const uint8_t L2_PIN_A = 3, L2_PIN_B = 4;   // cổng A3-A2: đèn #2 (bình thường / sấy / lỗi)
// [DÒ] Tổ hợp (bit0 = chân A, bit1 = chân B) làm sáng từng màu. 0 = tắt.
const uint8_t CODE_GREEN = 0b01, CODE_YELLOW = 0b10, CODE_RED = 0b11;

// ---- Nút (2 mạch, mỗi mạch 2 nút)
const uint8_t BTN_MODE  = 6;    // [DÒ] D3 - nút đổi chế độ
const uint8_t BTN_START = 7;    // [DÒ] D4 - nút Start
const uint8_t BTN_STOP  = 8;    // [DÒ] D5 - nút Stop
const uint8_t BTN_RESET = 9;    // [DÒ] D6 - nút Reset
const bool BTN_ACTIVE_LOW = true;   // [DÒ] nhấn = LOW

// ---- LCD 16x2 I2C ở cổng I2C4. Địa chỉ được tự dò lúc khởi động.
const uint8_t LCD_SDA = 11, LCD_SCL = 12;
