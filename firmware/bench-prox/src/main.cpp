// Skylar bench: proximity sources.
//  - LTR-553ALS (0x23) on the head's internal I2C: 11-bit IR proximity + ambient light
//  - VL53L0X (0x29) on PORT.A (SCL G1, SDA G2): time-of-flight range in mm
// Serial: n = cycle LTR IR pulse count (1/4/8/15), l = cycle LED current,
//         s = rescan PORT.A, f = fast/slow print (5 Hz / 20 Hz)
#include <M5Unified.h>
#include <Wire.h>
#include <VL53L0X.h>
#include <algorithm>

static const uint8_t LTR = 0x23;
static VL53L0X tof;
static bool tofOk = false, ltrOk = false;
static int pulses = 15;
static int ledIdx = 4;                       // 0..4 -> 5,10,20,50,100 mA
static const int ledMa[] = {5, 10, 20, 50, 100};
static uint32_t periodMs = 200;

static bool ltrWrite(uint8_t reg, uint8_t v) { return M5.In_I2C.writeRegister8(LTR, reg, v, 400000); }
static uint8_t ltrRead(uint8_t reg) { return M5.In_I2C.readRegister8(LTR, reg, 400000); }

static void ltrConfigure() {
  ltrWrite(0x82, 0x60 | (3 << 3) | ledIdx);  // PS_LED: 60 kHz, 100 % duty, current
  ltrWrite(0x83, pulses);                    // PS_N_PULSES
  ltrWrite(0x84, 0x00);                      // PS_MEAS_RATE 50 ms
  ltrWrite(0x85, 0x01);                      // ALS: 100 ms integration, 100 ms rate
  ltrWrite(0x80, 0x01);                      // ALS active, gain 1x
  ltrWrite(0x81, 0x03);                      // PS active
  Serial.printf("ltr: pulses %d, led %d mA\n", pulses, ledMa[ledIdx]);
}

static void scanPortA() {
  Serial.print("PORT.A scan:");
  for (uint8_t a = 8; a < 0x78; ++a) { Wire.beginTransmission(a); if (Wire.endTransmission() == 0) Serial.printf(" 0x%02X", a); }
  Serial.println();
}

static int readPs() { uint8_t b[2]; M5.In_I2C.readRegister(LTR, 0x8D, b, 2, 400000); return ((b[1] & 0x07) << 8) | b[0]; }

// Guided calibration: the screen says where to hold a hand; each step logs min/median/max.
static void guided() {
  static const int cm[] = {0, 30, 20, 15, 10, 7, 5, 3, 1};   // 0 = nothing in front
  for (int s = 0; s < 9; ++s) {
    M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(3); M5.Display.setCursor(8, 40);
    if (cm[s] == 0) M5.Display.print("HAND AWAY"); else M5.Display.printf("HOLD %d cm", cm[s]);
    for (int c = 3; c > 0; --c) { M5.Display.fillRect(8, 100, 200, 40, TFT_BLACK); M5.Display.setCursor(8, 100); M5.Display.printf("in %d", c); delay(1000); }
    M5.Display.fillRect(8, 100, 300, 40, TFT_BLACK); M5.Display.setCursor(8, 100); M5.Display.setTextColor(TFT_GREEN); M5.Display.print("measuring"); M5.Display.setTextColor(TFT_WHITE);
    int v[40];
    for (int i = 0; i < 40; ++i) { v[i] = readPs(); delay(55); }
    std::sort(v, v + 40);
    Serial.printf("cal %2d cm: min %4d median %4d max %4d\n", cm[s], v[0], v[20], v[39]);
  }
  M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2); M5.Display.setCursor(8, 8); M5.Display.println("bench-prox");
  Serial.println("cal done");
}

void setup() {
  auto cfg = M5.config(); M5.begin(cfg);
  Serial.begin(115200); Serial.setTxTimeoutMs(0); delay(300);
  M5.Display.setRotation(0); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-prox");

  uint8_t part = ltrRead(0x86), manu = ltrRead(0x87);
  ltrOk = part == 0x92;
  Serial.printf("ltr: part 0x%02X manufacturer 0x%02X %s\n", part, manu, ltrOk ? "OK" : "unexpected");
  ltrConfigure();

  Wire.begin(2, 1, 400000);                  // PORT.A: SDA G2, SCL G1
  scanPortA();
  tof.setBus(&Wire); tof.setTimeout(200);
  tofOk = tof.init();
  if (tofOk) { tof.setMeasurementTimingBudget(33000); tof.startContinuous(50); }
  Serial.printf("tof: VL53L0X %s\n", tofOk ? "OK" : "init FAILED");
}

void loop() {
  M5.update();
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 'n') { pulses = pulses == 1 ? 4 : (pulses == 4 ? 8 : (pulses == 8 ? 15 : 1)); ltrConfigure(); }
    if (ch == 'l') { ledIdx = (ledIdx + 1) % 5; ltrConfigure(); }
    if (ch == 's') scanPortA();
    if (ch == 'g') guided();
    if (ch == 'f') periodMs = periodMs == 200 ? 50 : 200;
  }
  static uint32_t last = 0;
  if (millis() - last < periodMs) return;
  last = millis();
  uint8_t b[2];
  M5.In_I2C.readRegister(LTR, 0x8D, b, 2, 400000);
  int ps = ((b[1] & 0x07) << 8) | b[0]; bool sat = b[1] & 0x80;
  uint8_t a[4]; M5.In_I2C.readRegister(LTR, 0x88, a, 4, 400000);   // CH1 then CH0
  int ch1 = a[0] | (a[1] << 8), ch0 = a[2] | (a[3] << 8);
  int mm = -1; bool to = false;
  if (tofOk) { mm = tof.readRangeContinuousMillimeters(); to = tof.timeoutOccurred(); }
  Serial.printf("ps %4d%s als %5d/%5d tof %4d mm%s\n", ps, sat ? "*" : " ", ch0, ch1, mm, to ? " TIMEOUT" : "");
  M5.Display.fillRect(0, 50, 320, 150, TFT_BLACK);
  M5.Display.setTextSize(3);
  M5.Display.setCursor(8, 60);  M5.Display.printf("prox %d%s", ps, sat ? "*" : "");
  M5.Display.setCursor(8, 100); M5.Display.printf("tof  %d mm", mm);
  M5.Display.setCursor(8, 140); M5.Display.printf("als  %d", ch0);
  M5.Display.setTextSize(1); M5.Display.setCursor(8, 185); M5.Display.printf("pulses %d  led %d mA  %s", pulses, ledMa[ledIdx], tofOk ? "tof ok" : "NO TOF");
}
