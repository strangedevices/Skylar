// Skylar bring-up: "hello Skylar" on the StackChan (M5Stack CoreS3 head).
// Shows a greeting, says hello with a tone, reports PSRAM / flash / SD,
// and scans the internal I2C bus for the StackChan body devices.
#include <M5Unified.h>
#include <SD.h>

static bool sdOk = false;

struct KnownDevice { uint8_t addr; const char* name; };
static const KnownDevice kBody[] = {
  {0x41, "INA226 battery monitor"},
  {0x50, "ST25R3916 NFC"},
  {0x68, "Si12T touch zones"},
  {0x6F, "PY32L020 IO expander (servo power, LEDs)"},
  {0x71, "PY32L020 IO expander (alt addr)"},
};
static const KnownDevice kHead[] = {
  {0x34, "AXP2101 PMIC"}, {0x36, "AW88298 amp"}, {0x38, "FT6336 touch"},
  {0x40, "ES7210 mic codec"}, {0x51, "BM8563 RTC"}, {0x58, "AW9523 expander"},
  {0x69, "BMI270 IMU"}, {0x23, "LTR553 light/prox"}, {0x21, "GC0308 camera"},
};

static const char* lookup(uint8_t a, const KnownDevice* t, size_t n) {
  for (size_t i = 0; i < n; ++i) if (t[i].addr == a) return t[i].name;
  return nullptr;
}

static void scanI2C() {
  int body = 0;
  M5.Display.println("I2C scan (G11/G12):");
  for (uint8_t a = 0x08; a < 0x78; ++a) {
    if (!M5.In_I2C.start(a, false, 100000)) continue;
    bool ack = M5.In_I2C.stop();
    if (!ack) continue;
    const char* b = lookup(a, kBody, sizeof(kBody) / sizeof(kBody[0]));
    const char* h = lookup(a, kHead, sizeof(kHead) / sizeof(kHead[0]));
    Serial.printf("  0x%02X %s %s\n", a, b ? "BODY" : (h ? "head" : "?"),
                  b ? b : (h ? h : "unknown"));
    if (b) { ++body; M5.Display.printf(" body 0x%02X %s\n", a, b); }
  }
  Serial.printf("body devices found: %d\n", body);
  if (body == 0) M5.Display.println(" no body devices seen");
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  delay(300);

  // Rotation 0 is the CoreS3 panel's native 320x240 landscape, which is how the
  // head sits in the StackChan cradle (rotation 1 is portrait). Use 2 if upside down.
  M5.Display.setRotation(0);
  const int w = M5.Display.width();
  const int h = M5.Display.height();
  Serial.printf("display %dx%d rotation %d\n", w, h, M5.Display.getRotation());
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextSize(3);
  M5.Display.setCursor(8, 8);
  M5.Display.setTextColor(TFT_CYAN, TFT_BLACK);
  M5.Display.println("hello Skylar");
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);

  M5.Speaker.setVolume(96);
  M5.Speaker.tone(660, 120); delay(150);
  M5.Speaker.tone(880, 160); delay(200);

  SPI.begin(GPIO_NUM_36, GPIO_NUM_35, GPIO_NUM_37, GPIO_NUM_4);
  sdOk = SD.begin(GPIO_NUM_4, SPI, 25000000);

  unsigned psramKb = (unsigned)(ESP.getPsramSize() / 1024);
  unsigned flashMb = (unsigned)(ESP.getFlashChipSize() / (1024 * 1024));
  M5.Display.printf("board: %d  PSRAM %u KB  flash %u MB\n", (int)M5.getBoard(), psramKb, flashMb);
  M5.Display.printf("SD card: %s", sdOk ? "OK" : "not found");
  if (sdOk) M5.Display.printf(" (%llu MB)", SD.cardSize() / (1024ULL * 1024ULL));
  M5.Display.println();
  Serial.printf("hello Skylar: board %d, PSRAM %u KB, flash %u MB, SD %s\n",
                (int)M5.getBoard(), psramKb, flashMb, sdOk ? "OK" : "missing");
  scanI2C();
  Serial.println("ready (serial: i = rescan I2C, b = beep)");
}

void loop() {
  M5.update();
  static uint32_t last = 0;
  if (millis() - last >= 1000) {
    last = millis();
    const int y = M5.Display.height() - 36;
    M5.Display.fillRect(0, y, M5.Display.width(), 16, TFT_BLACK);
    M5.Display.setCursor(8, y);
    M5.Display.printf("uptime %lu s   bat %d%%", millis() / 1000, M5.Power.getBatteryLevel());
    Serial.printf("uptime %lu s bat %d%%\n", millis() / 1000, M5.Power.getBatteryLevel());
  }
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 'i') { Serial.println("rescan:"); scanI2C(); }
    else if (ch == 'b') { M5.Speaker.tone(880, 150); Serial.println("beep"); }
  }
  if (M5.Touch.getCount() > 0) {
    auto t = M5.Touch.getDetail();
    M5.Display.setCursor(8, M5.Display.height() - 18);
    M5.Display.printf("touch %3d,%3d   ", t.x, t.y);
  }
}
