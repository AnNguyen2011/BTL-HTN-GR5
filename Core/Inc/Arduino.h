/* Arduino.h - lớp tương thích nhỏ để washer_app.cpp (cùng mã nguồn với bản ATmega328P)
 * chạy trên STM32F103 bằng thư viện HAL. Chỉ có những gì washer_app dùng tới. */
#ifndef ARDUINO_COMPAT_H
#define ARDUINO_COMPAT_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "main.h"

/* Bộ nhớ: STM32 đọc thẳng hằng số trong flash, không cần PROGMEM */
#define PROGMEM
#define PSTR(s) (s)
#define F(s) (s)
typedef char __FlashStringHelper;
#define pgm_read_byte(a) (*(const uint8_t *)(a))
#define pgm_read_word(a) (*(a))
#define strcmp_P strcmp
#define _BV(b) (1UL << (b))

/* Chân kiểu Arduino Uno (D0..D13, A0..A5) -> chân STM32, xem bảng PIN_MAP trong arduino_compat.cpp */
enum { A0 = 14, A1, A2, A3, A4, A5 };
#define LOW 0
#define HIGH 1
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2

uint32_t millis(void);
void delay(uint32_t ms);
void pinMode(uint8_t pin, uint8_t mode);           /* chân đã cấu hình trong MX_GPIO_Init: không làm gì */
void digitalWrite(uint8_t pin, uint8_t v);
int digitalRead(uint8_t pin);
void analogWrite(uint8_t pin, int v);              /* chỉ D6 -> TIM3_CH1 (PA6) */
int16_t adcHw(uint8_t ch);                         /* kênh kiểu Arduino 0/4/5 -> ADC1_IN0/IN1/IN2; 10 bit hoặc -1 */

class SerialPort {
 public:
  void begin(uint32_t baud);
  int available(void);
  int read(void);
  void write(char c);
  void print(const char *s) { while (*s) write(*s++); }
  void print(char c) { write(c); }
  void print(long v);
  void print(int v) { print((long)v); }
  void print(unsigned v) { print((long)v); }
  void print(unsigned long v) { print((long)v); }
  void print(int16_t v) { print((long)v); }
  void print(uint16_t v) { print((long)v); }
  void print(uint8_t v) { print((long)v); }
  void println(void) { write('\r'); write('\n'); }
  template <typename T> void println(T v) { print(v); println(); }
};
extern SerialPort Serial;
#endif
