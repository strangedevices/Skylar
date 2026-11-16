// Minimal BSP sketch: log every change of the Si12T top sensor intensities,
// with toggles for suspected noise sources.
// Serial: f = 20 fps sprite push on/off, l = SD log writes on/off,
//         a = speaker begin + tone, A = speaker end, g = gimbal move, k = recalibrate
#include <Arduino.h>
#include <M5StackChan.h>
#include <SD.h>

static uint8_t last[3] = {9, 9, 9};
static bool fps = false, sdlog = false, sdOk = false;
static LGFX_Sprite panel;
static uint32_t lastFrame = 0, lastLog = 0, n = 0;

void setup() {
  M5StackChan.begin();
  Serial.begin(115200);
  delay(300);
  auto& d = M5StackChan.Display();
  d.setRotation(0); d.fillScreen(TFT_BLACK); d.setTextSize(2); d.setCursor(8, 8); d.println("bench-touch");
  panel.setPsram(true); panel.setColorDepth(16); panel.createSprite(240, 238);
  SPI.begin(GPIO_NUM_36, GPIO_NUM_35, GPIO_NUM_37, GPIO_NUM_4);
  sdOk = SD.begin(GPIO_NUM_4, SPI, 25000000);
  Serial.printf("bench-touch ready, sd %d\n", (int)sdOk);
}

void loop() {
  M5StackChan.update();
  uint32_t now = millis();
  auto& in = M5StackChan.TouchSensor.getIntensities();
  if (in[0] != last[0] || in[1] != last[1] || in[2] != last[2]) {
    Serial.printf("+%lums top %u %u %u\n", now, in[0], in[1], in[2]);
    memcpy(last, in.data(), 3);
  }
  if (fps && now - lastFrame >= 50) {
    lastFrame = now;
    panel.fillScreen(TFT_BLACK);
    panel.fillCircle(120 + (int)(40 * sinf(now / 300.0f)), 119, 30, 0x7FFF);
    panel.pushSprite(&M5StackChan.Display(), 40, 1);
  }
  if (sdlog && sdOk && now - lastLog >= 100) {
    lastLog = now;
    File f = SD.open("/bench-touch.txt", FILE_APPEND);
    if (f) { f.printf("line %lu\n", n++); f.close(); }
  }
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 'f') { fps = !fps; Serial.printf("sprite push %d\n", (int)fps); }
    if (ch == 'l') { sdlog = !sdlog; Serial.printf("sd log %d\n", (int)sdlog); }
    if (ch == 'a') { M5.Speaker.begin(); M5.Speaker.setVolume(96); M5.Speaker.tone(880, 200); Serial.println("speaker on"); }
    if (ch == 'A') { M5.Speaker.end(); Serial.println("speaker off"); }
    if (ch == 'g') { M5StackChan.Motion.move(0, 450, 300); Serial.println("gimbal move"); }
    if (ch == 'k') { M5StackChan.TouchSensor.recalibrate(); Serial.println("recalibrated"); }
  }
  delay(5);
}
