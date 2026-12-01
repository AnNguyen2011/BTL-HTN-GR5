/* arduino_compat.cpp - hiện thực Arduino.h / LiquidCrystal.h trên STM32F103 bằng HAL
 *   Serial  : USART1 9600, bộ đệm vòng gửi/nhận bằng ngắt (không chặn vòng lặp chính)
 *   ADC     : ADC1 12 bit, đổi về 10 bit cho giống ATmega328P, có thời gian chờ
 *   PWM     : TIM3_CH1 (PA6), giá trị 0..255
 *   LCD     : HD44780 4 bit, ghi trực tiếp GPIO */
#include "Arduino.h"
#include "LiquidCrystal.h"

void setup(void);   // trong washer_app.cpp
void loop(void);

/* ---- Bảng chân: số chân kiểu Arduino -> (cổng, chân) STM32 */
struct PinDef { GPIO_TypeDef *port; uint16_t pin; };
static const PinDef PIN_MAP[20] = {
  {0, 0}, {0, 0},                                   /* D0, D1: USART1 */
  {GPIOB, VALVE_Pin}, {GPIOB, PUMP_Pin}, {GPIOB, HEATER_Pin}, {GPIOB, FAN_Pin},
  {GPIOA, MOTOR_PWM_Pin},                           /* D6: PWM */
  {GPIOB, LCD_D7_Pin}, {GPIOB, LCD_D6_Pin}, {GPIOB, LCD_D5_Pin}, {GPIOB, LCD_D4_Pin},
  {GPIOB, LCD_E_Pin}, {GPIOB, LCD_RS_Pin}, {GPIOB, LED_GREEN_Pin},
  {GPIOA, BTN_ADC_Pin}, {GPIOA, DOOR_Pin}, {GPIOB, BUZZER_Pin}, {GPIOB, LED_RED_Pin},
  {GPIOA, LM35_Pin}, {GPIOA, POT_Pin},
};

uint32_t millis(void) { return HAL_GetTick(); }
void delay(uint32_t ms) { HAL_Delay(ms); }
void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t pin, uint8_t v) {
  if (pin < 20 && PIN_MAP[pin].port) HAL_GPIO_WritePin(PIN_MAP[pin].port, PIN_MAP[pin].pin, v ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
int digitalRead(uint8_t pin) {
  return (pin < 20 && PIN_MAP[pin].port && HAL_GPIO_ReadPin(PIN_MAP[pin].port, PIN_MAP[pin].pin) == GPIO_PIN_SET) ? HIGH : LOW;
}
void analogWrite(uint8_t pin, int v) {
  if (pin == 6) __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, v < 0 ? 0 : v > 255 ? 255 : v);
}

int16_t adcHw(uint8_t ch) {
  ADC_ChannelConfTypeDef c = {0};
  c.Channel = ch == 4 ? ADC_CHANNEL_1 : ch == 5 ? ADC_CHANNEL_2 : ADC_CHANNEL_0;
  c.Rank = ADC_REGULAR_RANK_1;
  c.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &c) != HAL_OK) return -1;
  if (HAL_ADC_Start(&hadc1) != HAL_OK) return -1;
  if (HAL_ADC_PollForConversion(&hadc1, 3) != HAL_OK) { HAL_ADC_Stop(&hadc1); return -1; }
  uint32_t v = HAL_ADC_GetValue(&hadc1);
  HAL_ADC_Stop(&hadc1);
  return (int16_t)(v >> 2);                         /* 12 bit -> 10 bit */
}

/* ---- Serial: USART1 + bộ đệm vòng */
SerialPort Serial;
static volatile uint8_t rx_buf[64], tx_buf[256];
static volatile uint8_t rx_h, rx_t, tx_h, tx_t;

void SerialPort::begin(uint32_t) {
  __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);
  HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART1_IRQn);
}
int SerialPort::available(void) { return (uint8_t)(rx_h - rx_t) & 63; }
int SerialPort::read(void) {
  if (rx_h == rx_t) return -1;
  uint8_t c = rx_buf[rx_t]; rx_t = (rx_t + 1) & 63; return c;
}
void SerialPort::write(char c) {
  uint8_t n = (uint8_t)(tx_h + 1);
  while (n == tx_t) {}                              /* bộ đệm đầy: chờ ngắt gửi bớt */
  tx_buf[tx_h] = (uint8_t)c; tx_h = n;
  __HAL_UART_ENABLE_IT(&huart1, UART_IT_TXE);
}
void SerialPort::print(long v) {
  char b[12]; int i = 0; unsigned long u = v < 0 ? -(unsigned long)v : (unsigned long)v;
  if (v < 0) write('-');
  do { b[i++] = (char)('0' + u % 10); u /= 10; } while (u);
  while (i) write(b[--i]);
}

extern "C" void USART1_IRQHandler(void) {
  uint32_t sr = USART1->SR;
  if (sr & USART_SR_RXNE) {
    uint8_t c = (uint8_t)USART1->DR, n = (rx_h + 1) & 63;
    if (n != rx_t) { rx_buf[rx_h] = c; rx_h = n; }
  } else if (sr & USART_SR_ORE) (void)USART1->DR;
  if ((sr & USART_SR_TXE) && (USART1->CR1 & USART_CR1_TXEIE)) {
    if (tx_h != tx_t) { USART1->DR = tx_buf[tx_t]; tx_t++; }
    else USART1->CR1 &= ~USART_CR1_TXEIE;
  }
}

/* ---- LCD HD44780 4 bit */
static void delay_us(uint32_t us) {                 /* ~ đúng ở 8 MHz; chỉ dùng cho LCD */
  for (volatile uint32_t i = 0; i < us * 2; i++) {}
}
void LiquidCrystal::nibble(uint8_t v) {
  for (uint8_t i = 0; i < 4; i++) digitalWrite(d_[i], (v >> i) & 1);
  digitalWrite(en_, HIGH); delay_us(2); digitalWrite(en_, LOW); delay_us(50);
}
void LiquidCrystal::cmd(uint8_t v) { digitalWrite(rs_, LOW); nibble(v >> 4); nibble(v); }
void LiquidCrystal::data(uint8_t v) { digitalWrite(rs_, HIGH); nibble(v >> 4); nibble(v); }
void LiquidCrystal::begin(uint8_t, uint8_t) {
  HAL_Delay(50);
  digitalWrite(rs_, LOW); digitalWrite(en_, LOW);
  nibble(0x03); HAL_Delay(5); nibble(0x03); HAL_Delay(1); nibble(0x03); nibble(0x02);   /* vào chế độ 4 bit */
  cmd(0x28); cmd(0x0C); cmd(0x06); clear();
}
void LiquidCrystal::clear(void) { cmd(0x01); HAL_Delay(2); }
void LiquidCrystal::setCursor(uint8_t col, uint8_t row) { cmd(0x80 | (col + (row ? 0x40 : 0))); }

/* ---- gọi từ main.c */
extern "C" void app_setup(void) { setup(); }
extern "C" void app_loop(void) { loop(); }
