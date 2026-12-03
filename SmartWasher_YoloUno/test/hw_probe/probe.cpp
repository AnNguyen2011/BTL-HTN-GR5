// Dò phần cứng Yolo UNO: địa chỉ LCD, tổ hợp màu của 2 mạch đèn, chân của 4 nút.
#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// Đèn: {chân thứ nhất, chân thứ hai} của mỗi cổng Grove
const uint8_t LIGHT[2][2] = {{1, 2}, {3, 4}};          // A0,A1 | A2,A3
const char *LIGHT_NAME[2] = {"Den #1 (A1-A0)", "Den #2 (A3-A2)"};
const uint8_t BTN[4] = {6, 7, 8, 9};                  // D3 D4 D5 D6
const char *BTN_NAME[4] = {"D3(GPIO6)", "D4(GPIO7)", "D5(GPIO8)", "D6(GPIO9)"};
LiquidCrystal_I2C *lcd = nullptr;
uint8_t gAddr = 0;

void setup() {
  Serial.begin(115200);
  delay(2000);
  Serial.println("\n=== DO PHAN CUNG ===");
  Wire.begin(11, 12);
  uint8_t &addr = gAddr;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf("I2C: thay thiet bi o 0x%02X\n", a); if (!addr) addr = a; }
  }
  if (addr) {
    lcd = new LiquidCrystal_I2C(addr, 16, 2);
    lcd->init(); lcd->backlight();
    lcd->setCursor(0, 0); lcd->print("HELLO YOLO UNO");
    lcd->setCursor(0, 1); lcd->printf("LCD 0x%02X", addr);
  } else Serial.println("I2C: KHONG thay LCD (kiem tra cong I2C4)");
  for (auto &l : LIGHT) for (uint8_t p : l) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  for (uint8_t p : BTN) pinMode(p, INPUT_PULLUP);
  Serial.println("Den: moi to hop sang 2 s. Ghi lai mau nhin thay. Nut: nhan tung nut de xem chan.");
}

void loop() {
  static uint32_t next = 0; static uint8_t step = 0;
  if (millis() >= next) {
    next = millis() + 2000;
    uint8_t m = step / 4, c = step % 4;               // c: bit0 -> chân 1, bit1 -> chân 2
    for (uint8_t k = 0; k < 2; k++) { digitalWrite(LIGHT[k][0], LOW); digitalWrite(LIGHT[k][1], LOW); }
    digitalWrite(LIGHT[m][0], c & 1); digitalWrite(LIGHT[m][1], (c >> 1) & 1);
    if (step == 0) Serial.printf("LCD I2C: %s 0x%02X\n", gAddr ? "thay" : "KHONG thay", gAddr);
    Serial.printf("%s: GPIO%u=%u GPIO%u=%u\n", LIGHT_NAME[m], LIGHT[m][0], c & 1, LIGHT[m][1], (c >> 1) & 1);
    if (lcd) { lcd->setCursor(0, 1); lcd->printf("Den%u: %u%u        ", m + 1, c & 1, (c >> 1) & 1); }
    step = (step + 1) % 8;
  }
  static int8_t last[4] = {-1, -1, -1, -1};
  for (uint8_t i = 0; i < 4; i++) {
    int8_t v = digitalRead(BTN[i]);
    if (v != last[i]) { last[i] = v; Serial.printf("Nut %s = %s\n", BTN_NAME[i], v ? "HIGH" : "LOW"); }
  }
  delay(20);
}
