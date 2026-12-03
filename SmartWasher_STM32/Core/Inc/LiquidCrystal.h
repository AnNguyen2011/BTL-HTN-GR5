/* LiquidCrystal.h - driver HD44780 (LM016L) 4 bit tối giản cho STM32, giống API Arduino */
#ifndef LIQUIDCRYSTAL_COMPAT_H
#define LIQUIDCRYSTAL_COMPAT_H
#include "Arduino.h"
class LiquidCrystal {
 public:
  LiquidCrystal(uint8_t rs, uint8_t en, uint8_t d4, uint8_t d5, uint8_t d6, uint8_t d7)
      : rs_(rs), en_(en) { d_[0] = d4; d_[1] = d5; d_[2] = d6; d_[3] = d7; }
  void begin(uint8_t cols, uint8_t rows);
  void clear(void);
  void setCursor(uint8_t col, uint8_t row);
  void print(const char *s) { while (*s) data(*s++); }
 private:
  void nibble(uint8_t v);
  void cmd(uint8_t v);
  void data(uint8_t v);
  uint8_t rs_, en_, d_[4];
};
#endif
